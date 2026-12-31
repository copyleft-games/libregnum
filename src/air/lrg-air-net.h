/* lrg-air-net.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirNet: the air of one level on several machines.  The host decides what
 * happens; everybody works out for himself what that sounds and looks like.
 *
 * docs/modules/air/multiplayer.org has the rules.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_NET (lrg_air_net_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirNet, lrg_air_net, LRG, AIR_NET, GObject)

/**
 * lrg_air_net_new:
 * @world: the level on this machine
 * @host: whether this one decides
 *
 * Joins a level to those on other machines, for as long as the object lives.  A
 * world has one of them.
 *
 * The host decides shots, explosions, panes that break, valves, fans, taps and
 * the weather, and what is in the rooms.  On a guest guns, charges and panes wait
 * to be told: lrg_air_gun_component_fire() and
 * lrg_air_charge_component_detonate() do nothing there.
 *
 * Returns: (transfer full): a new #LrgAirNet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirNet * lrg_air_net_new (LrgWorld3D *world,
                             gboolean    host);

/**
 * lrg_air_net_take_events:
 * @self: an #LrgAirNet of the host
 *
 * What happened since the last call, for all guests.  Call it after each
 * lrg_world3d_step() and send it so that it arrives, and in order.
 *
 * Returns: (transfer full) (nullable): a message, %NULL when nothing happened
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_air_net_take_events (LrgAirNet *self);

/**
 * lrg_air_net_make_state:
 * @self: an #LrgAirNet of the host
 * @all: %TRUE for somebody who comes new: with the liquid on the floors, which is
 *   large; %FALSE for one a second or so, which may get lost
 *
 * How things are now: rooms, tanks, weather, what broke.
 *
 * Returns: (transfer full): a message
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_air_net_make_state (LrgAirNet *self,
                                 gboolean   all);

/**
 * lrg_air_net_apply:
 * @self: an #LrgAirNet of a guest
 * @message: what the host sent
 * @error: return location for a #GError
 *
 * Takes a message in.  What happened is played #LrgAirNet:delay seconds after it
 * did on the host, by this world's fixed clock.  A state that comes later than
 * something newer is left alone, which is no error.
 *
 * What is damaged, or has numbers in it that cannot be, is
 * %G_IO_ERROR_INVALID_DATA; a message of a build that says other things is
 * %G_IO_ERROR_NOT_SUPPORTED, as is one of lrg_air_net_take_things() while #LrgAirNet:things is
 * off, and one for a level that is gone %G_IO_ERROR_CLOSED.
 *
 * Returns: %FALSE for something that is no message; nothing has changed then
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_net_apply (LrgAirNet  *self,
                            GBytes     *message,
                            GError    **error);

/**
 * LRG_AIR_NET_LEAST:
 *
 * The least bytes that a message of lrg_air_net_take_things() may have.
 *
 * Since: 0.56
 */
#define LRG_AIR_NET_LEAST (600)

/**
 * lrg_air_net_take_things:
 * @self: an #LrgAirNet of the host, with #LrgAirNet:things on
 * @most: bytes of a message at most, %LRG_AIR_NET_LEAST and more
 *
 * What feet, guns, fires and smoke did since the last call, for all guests: steps, shots, jams and
 * how they were cleared, fuses, what caught fire or went out, what began or ended to smoke.  Call it
 * after each lrg_world3d_step(), and send all of it so that it arrives, in order.
 *
 * Returns: (transfer full) (nullable) (element-type GBytes): messages for lrg_air_net_apply(),
 *   %NULL when nothing happened
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_air_net_take_things (LrgAirNet *self,
                                     guint      most);

/**
 * lrg_air_net_make_things:
 * @self: an #LrgAirNet of the host, with #LrgAirNet:things on
 * @all: %TRUE for one guest who comes new, or whose lrg_air_net_needs_things() is: everything, with
 *   the marks on floors, the smoke that hides and the air that fires have used up; %FALSE for all
 *   guests: what is another than it was sent last, once a second or so
 * @most: bytes of a message at most, %LRG_AIR_NET_LEAST and more
 *
 * How feet, guns, fires and smoke are now.  What this returns goes the same way as that of
 * lrg_air_net_take_things(): it has to arrive, in order.
 *
 * Returns: (transfer full) (nullable) (element-type GBytes): messages for lrg_air_net_apply(),
 *   %NULL when there is nothing to say
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_air_net_make_things (LrgAirNet *self,
                                     gboolean   all,
                                     guint      most);

/**
 * lrg_air_net_needs_things:
 * @self: an #LrgAirNet of a guest
 *
 * A guest that has just come, or has missed a message, does not know how all feet, guns, fires and
 * smoke are.  Ask the host for lrg_air_net_make_things() with everything then.
 *
 * Returns: whether that is so; always %FALSE while #LrgAirNet:things is off
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_net_needs_things (LrgAirNet *self);

/**
 * lrg_air_net_is_host:
 * @self: an #LrgAirNet
 *
 * Returns: whether this machine decides
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_net_is_host (LrgAirNet *self);

G_END_DECLS
