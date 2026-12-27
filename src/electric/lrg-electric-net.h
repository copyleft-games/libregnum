/* lrg-electric-net.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgElectricNet: one installation on several machines. The host decides what is
 * switched, trips and breaks; everybody works out the volts for himself.
 *
 * docs/modules/electric/multiplayer.org has the rules.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "lrg-wiring.h"

G_BEGIN_DECLS

#define LRG_TYPE_ELECTRIC_NET (lrg_electric_net_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgElectricNet, lrg_electric_net, LRG, ELECTRIC_NET, GObject)

/**
 * lrg_electric_net_new:
 * @wiring: the installation on this machine, of a level that of its #LrgElectricComponent
 * @host: whether this one decides
 *
 * Joins an installation to those on other machines, for as long as the object lives.
 * A wiring has one of them.
 *
 * On a guest nothing opens, breaks or switches by itself, and lrg_wiring_set_closed(),
 * lrg_wiring_harm(), lrg_wiring_renew() and lrg_control_net_set() do nothing and return
 * %FALSE: send the player's wish to the host with a message of your own.
 *
 * Returns: (transfer full): a new #LrgElectricNet
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgElectricNet * lrg_electric_net_new (LrgWiring *wiring,
                                       gboolean   host);

/**
 * lrg_electric_net_take_events:
 * @self: an #LrgElectricNet of the host
 *
 * What was switched, tripped, broke or was renewed since the last call, for all
 * guests. Call it after each step and send it so that it arrives, and in order.
 *
 * Returns: (transfer full) (nullable): a message, %NULL when nothing happened
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_electric_net_take_events (LrgElectricNet *self);

/**
 * lrg_electric_net_make_state:
 * @self: an #LrgElectricNet of the host
 *
 * How everything is now, for somebody who comes new, and for all every few seconds:
 * batteries and heat are put right with it. One that is lost does no harm.
 *
 * Returns: (transfer full): a message
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_electric_net_make_state (LrgElectricNet *self);

/**
 * lrg_electric_net_apply:
 * @self: an #LrgElectricNet of a guest
 * @message: what the host sent
 * @error: return location for a #GError
 *
 * Takes a message in, at once. #LrgWiring::opened, #LrgWiring::harmed and
 * #LrgControlNet::changed are emitted for what happened. A message that comes later
 * than a newer state is left alone, which is no error; so is a part that is not here.
 *
 * What is damaged, or has numbers in it that cannot be, is %G_IO_ERROR_INVALID_DATA;
 * a message of another version is %G_IO_ERROR_NOT_SUPPORTED.
 *
 * Returns: %FALSE for something that is no message; nothing has changed then
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_net_apply (LrgElectricNet  *self,
                                 GBytes          *message,
                                 GError         **error);

/**
 * lrg_electric_net_is_host:
 * @self: an #LrgElectricNet
 *
 * Returns: whether this machine decides
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_net_is_host (LrgElectricNet *self);

G_END_DECLS
