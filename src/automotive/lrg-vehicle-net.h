/* lrg-vehicle-net.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleNet: the vehicles of a server, for players who look at them and drive them.
 *
 * docs/modules/automotive/net.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_NET (lrg_vehicle_net_get_type ())

/**
 * LrgVehicleNet:
 *
 * The side of a server that decides where vehicles are.  It takes what drivers do from their
 * reports, and makes pages for each viewer: the vehicles near by as small rounded records, and
 * the viewer's own one exactly, so that #LrgVehicleReplica can drive it ahead of the server.
 * A client never says where its vehicle is, so it cannot lie about that.
 *
 * Messages may be lost, doubled or come in another order.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleNet, lrg_vehicle_net, LRG, VEHICLE_NET, GObject)

/**
 * lrg_vehicle_net_new:
 *
 * Returns: (transfer full): a new #LrgVehicleNet without vehicles
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleNet * lrg_vehicle_net_new (void);

/**
 * lrg_vehicle_net_add:
 * @self: an #LrgVehicleNet
 * @id: its number, the same on all machines, not 0
 * @vehicle: the vehicle
 *
 * Returns: %FALSE when @id is taken
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_net_add (LrgVehicleNet            *self,
                              guint                     id,
                              LrgMotorVehicleComponent *vehicle);

/**
 * lrg_vehicle_net_remove:
 * @self: an #LrgVehicleNet
 * @id: number of a vehicle
 *
 * Forgets a vehicle, before it is taken out of the level.  Viewers are told that it is gone.
 *
 * Returns: whether there was one
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_net_remove (LrgVehicleNet *self,
                                 guint          id);

/**
 * lrg_vehicle_net_set_driver:
 * @self: an #LrgVehicleNet
 * @viewer: number of a player
 * @id: the vehicle that this player drives, 0 for none
 *
 * Whose reports drive which vehicle.  Who drove it before does not any more.  A vehicle
 * without a driver is left alone: the server, or an AI, may set its controls.
 *
 * Returns: %FALSE when there is no such vehicle
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_net_set_driver (LrgVehicleNet *self,
                                     guint          viewer,
                                     guint          id);

/**
 * lrg_vehicle_net_get_driven:
 * @self: an #LrgVehicleNet
 * @viewer: number of a player
 *
 * Returns: the vehicle that this player drives, 0 for none
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_net_get_driven (LrgVehicleNet *self,
                                  guint          viewer);

/**
 * lrg_vehicle_net_begin_step:
 * @self: an #LrgVehicleNet
 *
 * Gives each driven vehicle what its driver did in the next tick.  Call it before each step
 * of the world.  One tick of a driver counts for one step, however many come: who sends them
 * faster does not drive faster.  While none has come the last one holds, and after half a
 * second the pedals are let go.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_net_begin_step (LrgVehicleNet *self);

/**
 * lrg_vehicle_net_end_step:
 * @self: an #LrgVehicleNet
 *
 * Looks where everything is now.  Call it after each step of the world.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_net_end_step (LrgVehicleNet *self);

/**
 * lrg_vehicle_net_get_tick:
 * @self: an #LrgVehicleNet
 *
 * Returns: how many steps were ended
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint32 lrg_vehicle_net_get_tick (LrgVehicleNet *self);

/**
 * lrg_vehicle_net_take_report:
 * @self: an #LrgVehicleNet
 * @viewer: the player that it came from, as the transport knows it
 * @report: a message of lrg_vehicle_replica_make_report()
 * @error: return location for an error
 *
 * What a player did and what has arrived there.  The bytes are not trusted.
 *
 * Returns: %FALSE with %G_IO_ERROR_INVALID_DATA for something that no replica says, or
 *   %G_IO_ERROR_NOT_SUPPORTED for one of another version; nothing has changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_net_take_report (LrgVehicleNet  *self,
                                      guint           viewer,
                                      GBytes         *report,
                                      GError        **error);

/**
 * lrg_vehicle_net_build_page:
 * @self: an #LrgVehicleNet
 * @viewer: number of a player
 * @x: m, where this player looks from
 * @y: m
 * @z: m
 * @radius: m around there that vehicles are sent of
 * @budget: most bytes of the page, 160 at least
 * @more: (out) (optional): whether something did not fit
 *
 * What one player is told now.  Near vehicles, and those that waited longest, come first;
 * what stands still is not sent again.  Ask for one page each few ticks (three at 60 steps a
 * second are 20 a second), and for another one while @more says so and there is room.
 *
 * Returns: (transfer full): a message for lrg_vehicle_replica_take()
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_vehicle_net_build_page (LrgVehicleNet *self,
                                     guint          viewer,
                                     gdouble        x,
                                     gdouble        y,
                                     gdouble        z,
                                     gdouble        radius,
                                     guint          budget,
                                     gboolean      *more);

/**
 * lrg_vehicle_net_forget:
 * @self: an #LrgVehicleNet
 * @viewer: a player who has gone, or who begins anew
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_net_forget (LrgVehicleNet *self,
                             guint          viewer);

/**
 * lrg_vehicle_net_get_counters:
 * @self: an #LrgVehicleNet
 * @pages: (out) (optional): how many messages were made
 * @records: (out) (optional): how many records of vehicles were in them
 * @states: (out) (optional): how often the whole state of a vehicle was begun to be sent, to a
 *   driver whose own had gone another way
 *
 * Work done so far.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_net_get_counters (LrgVehicleNet *self,
                                   guint64       *pages,
                                   guint64       *records,
                                   guint64       *states);

G_END_DECLS
