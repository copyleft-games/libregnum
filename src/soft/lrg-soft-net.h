/* lrg-soft-net.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftNet: what is bent, dented and snapped is so for everybody who plays.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_NET (lrg_soft_net_get_type ())

/**
 * LrgSoftNet:
 *
 * The host decides, as with #LrgFailureNet.  How a rod sways or a cushion trembles each
 * player works out alone, for nobody can tell the difference; what stays is told: that a rod
 * or a spring is bent, cut or snapped, that a soft body is dented or lies elsewhere.  On a
 * guest nothing stays bent and nothing snaps until the host has said so.  It makes and reads
 * bytes; the game sends them, in the order they were made.
 *
 * |[<!-- language="C" -->
 * // host, some times a second
 * g_autoptr(GBytes) news = lrg_soft_net_take_events (net);
 * // for who comes later, or asks for it
 * g_autoptr(GBytes) all = lrg_soft_net_make_state (net);
 * // guest
 * if (!lrg_soft_net_apply (net, bytes, &error) || lrg_soft_net_needs_state (net))
 *         ask_the_host ();
 * ]|
 *
 * It knows `rod3d`, `spring3d` and `softbody3d` of entities with a GUID or a name.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftNet, lrg_soft_net, LRG, SOFT_NET, GObject)

/**
 * lrg_soft_net_new:
 * @world: a level; it has one of these at most, the last one counts
 * @host: whether what happens here is what happens
 *
 * Returns: (transfer full): a new #LrgSoftNet
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgSoftNet * lrg_soft_net_new (LrgWorld3D *world,
                               gboolean    host);

/**
 * lrg_soft_net_is_host:
 * @self: an #LrgSoftNet
 *
 * Returns: whether what happens here is what happens
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_net_is_host (LrgSoftNet *self);

/**
 * lrg_soft_net_take_events:
 * @self: an #LrgSoftNet of a host
 *
 * What is otherwise than when it was asked last, all that belongs to each such thing.
 *
 * Returns: (transfer full) (nullable): bytes for all guests, %NULL when there is no news
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_soft_net_take_events (LrgSoftNet *self);

/**
 * lrg_soft_net_make_state:
 * @self: an #LrgSoftNet of a host
 *
 * Returns: (transfer full): bytes for one guest: how everything is now
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_soft_net_make_state (LrgSoftNet *self);

/**
 * lrg_soft_net_apply:
 * @self: an #LrgSoftNet of a guest
 * @bytes: what the host sent, of either kind
 * @error: return location for a #GError
 *
 * What is about a thing that is not here, is switched off or is not made yet waits for that, the
 * last of each: there is no need to ask again.  News of a host that began anew count for
 * nothing until its state is here (lrg_soft_net_needs_state()).
 *
 * Returns: %FALSE with @error set for bytes that make no sense; nothing is changed then
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_net_apply (LrgSoftNet  *self,
                             GBytes      *bytes,
                             GError     **error);

/**
 * lrg_soft_net_needs_state:
 * @self: an #LrgSoftNet
 *
 * Returns: %TRUE when something is missing: at first, after a message that was lost, or when
 *   another host speaks.  Ask the host for lrg_soft_net_make_state()
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_net_needs_state (LrgSoftNet *self);

G_END_DECLS
