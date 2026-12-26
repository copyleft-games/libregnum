/* lrg-failure-net.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFailureNet: the same scars for everybody who plays.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_FAILURE_NET (lrg_failure_net_get_type ())

/**
 * LrgFailureNet:
 *
 * The host says what happened to things, its guests show the same marks.  It makes and
 * reads bytes; the game sends them, each kind in the order it was made.  A guest works
 * out no scars of its own: bullets, blows and blasts leave none there until the host has
 * told of them.
 *
 * |[<!-- language="C" -->
 * // host, each tick
 * g_autoptr(GBytes) news = lrg_failure_net_take_events (net);
 * // for who comes later, or asks for it
 * g_autoptr(GBytes) all = lrg_failure_net_make_state (net);
 * // guest
 * if (!lrg_failure_net_apply (net, bytes, &error) || lrg_failure_net_needs_state (net))
 *         ask_the_host ();
 * ]|
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureNet, lrg_failure_net, LRG, FAILURE_NET, GObject)

/**
 * lrg_failure_net_new:
 * @world: a level; it has one of these at most, the last one counts
 * @host: whether what happens here is what happens
 *
 * Returns: (transfer full): a new #LrgFailureNet
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureNet * lrg_failure_net_new (LrgWorld3D *world,
                                     gboolean    host);

/**
 * lrg_failure_net_is_host:
 * @self: an #LrgFailureNet
 *
 * Returns: %TRUE for the one that works out what breaks, %FALSE for one that is told
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_net_is_host (LrgFailureNet *self);

/**
 * lrg_failure_net_take_events:
 * @self: an #LrgFailureNet of a host
 *
 * Returns: (transfer full) (nullable): what happened since the last call, for all guests;
 *   %NULL when nothing did
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_failure_net_take_events (LrgFailureNet *self);

/**
 * lrg_failure_net_make_state:
 * @self: an #LrgFailureNet of a host
 *
 * Returns: (transfer full): all scars of the level, for one who joins
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_failure_net_make_state (LrgFailureNet *self);

/**
 * lrg_failure_net_apply:
 * @self: an #LrgFailureNet of a guest
 * @bytes: a message of the host, of either kind
 * @error: (nullable): return location for a #GError
 *
 * Reads all of it before anything changes, and believes nothing in it: one that makes no
 * sense changes nothing, and a number that a thing cannot have is cut to one it can.
 * Events that are known already are passed over; what is about a thing that is not in the
 * level yet, a state too, waits until it is.
 *
 * Returns: %FALSE when it makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_net_apply (LrgFailureNet  *self,
                                GBytes         *bytes,
                                GError        **error);

/**
 * lrg_failure_net_needs_state:
 * @self: an #LrgFailureNet of a guest
 *
 * Returns: whether something is missing: it has had no state yet, or messages were lost,
 *   or more waited for things that are not there than it keeps.
 *   Ask the host for lrg_failure_net_make_state()
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_net_needs_state (LrgFailureNet *self);

G_END_DECLS
