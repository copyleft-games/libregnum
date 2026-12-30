/* lrg-vehicle-replica.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleReplica: the vehicles of a server on the machine of a player.
 *
 * docs/modules/automotive/net.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../replay/lrg-simulation.h"
#include "lrg-motor-input.h"
#include "lrg-motor-vehicle-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_REPLICA (lrg_vehicle_replica_get_type ())

/**
 * LrgVehicleReplica:
 *
 * The side of a player.  The vehicle that this player drives is simulated here with this
 * player's inputs at once, and put right when the server says something else: back to the tick
 * that the server speaks of, and all inputs since then once more.  All others are shown a
 * little in the past, between what the server said of them before and after.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleReplica, lrg_vehicle_replica, LRG, VEHICLE_REPLICA, GObject)

/**
 * lrg_vehicle_replica_new:
 * @simulation: whose #LrgSimulation::tick steps the world with the vehicles
 *
 * The objects of @simulation are what goes back in time when the own vehicle is put right:
 * an #LrgDynamicsState for loose things that it may push, for one.  Vehicles need not be
 * among them, and ground that comes from the server should not.
 *
 * Returns: (transfer full): a new #LrgVehicleReplica
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleReplica * lrg_vehicle_replica_new (LrgSimulation *simulation);

/**
 * lrg_vehicle_replica_add:
 * @self: an #LrgVehicleReplica
 * @id: its number on the server, not 0
 * @vehicle: the vehicle here, of the same definition
 *
 * Returns: %FALSE when @id has a vehicle already
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_replica_add (LrgVehicleReplica        *self,
                                  guint                     id,
                                  LrgMotorVehicleComponent *vehicle);

/**
 * lrg_vehicle_replica_remove:
 * @self: an #LrgVehicleReplica
 * @id: number of a vehicle
 *
 * Lets go of a vehicle, which is simulated here from then on.
 *
 * Returns: whether there was one
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_replica_remove (LrgVehicleReplica *self,
                                     guint              id);

/**
 * lrg_vehicle_replica_step:
 * @self: an #LrgVehicleReplica
 * @input: (nullable): what the player does, %NULL for the same as before
 *
 * One step of the game: puts right what the server said, gives the own vehicle @input, moves
 * the others, and steps the simulation.  Call it in place of lrg_simulation_step().  When the
 * own vehicle was wrong this steps the simulation several times.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_replica_step (LrgVehicleReplica   *self,
                               const LrgMotorInput *input);

/**
 * lrg_vehicle_replica_take:
 * @self: an #LrgVehicleReplica
 * @message: a message of lrg_vehicle_net_build_page()
 * @error: return location for an error
 *
 * Messages may come twice, late or in another order.  The bytes are not trusted.
 *
 * Returns: %FALSE with %G_IO_ERROR_INVALID_DATA for something that no server says, or
 *   %G_IO_ERROR_NOT_SUPPORTED for one of another version; nothing has changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_replica_take (LrgVehicleReplica  *self,
                                   GBytes             *message,
                                   GError            **error);

/**
 * lrg_vehicle_replica_make_report:
 * @self: an #LrgVehicleReplica
 *
 * What the player did, with everything that the server may not have yet, and what has arrived.
 * Send one after each step, or after every second one.
 *
 * Returns: (transfer full): a message for lrg_vehicle_net_take_report()
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_vehicle_replica_make_report (LrgVehicleReplica *self);

/**
 * lrg_vehicle_replica_get_own:
 * @self: an #LrgVehicleReplica
 *
 * Returns: the vehicle that this player drives, as the server said, 0 for none
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_replica_get_own (LrgVehicleReplica *self);

/**
 * lrg_vehicle_replica_set_delay:
 * @self: an #LrgVehicleReplica
 * @ticks: how far in the past the others are shown, 0 to 60; 6 at first
 *
 * Twice the ticks between two pages of the server, so that one of them may be lost.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_replica_set_delay (LrgVehicleReplica *self,
                                    guint              ticks);

/**
 * lrg_vehicle_replica_get_delay:
 * @self: an #LrgVehicleReplica
 *
 * Returns: ticks that the others are shown in the past
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_vehicle_replica_get_delay (LrgVehicleReplica *self);

/**
 * lrg_vehicle_replica_get_shown_tick:
 * @self: an #LrgVehicleReplica
 *
 * Returns: the tick of the server at which the others are shown now: what a shot of this
 *   player is to be compared with, see #LrgLagCompensator
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vehicle_replica_get_shown_tick (LrgVehicleReplica *self);

/**
 * lrg_vehicle_replica_get_error:
 * @self: an #LrgVehicleReplica
 *
 * Returns: m between where the server had the own vehicle and where it was here at the same
 *   input, the last time that the server spoke of it
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vehicle_replica_get_error (LrgVehicleReplica *self);

/**
 * lrg_vehicle_replica_get_counters:
 * @self: an #LrgVehicleReplica
 * @corrections: (out) (optional): how often the own vehicle was put right
 * @replayed: (out) (optional): how many ticks were simulated once more for that
 * @exact: (out) (optional): how often the server spoke of a state that was the same here to the bit
 *
 * Work done so far.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_replica_get_counters (LrgVehicleReplica *self,
                                       guint64           *corrections,
                                       guint64           *replayed,
                                       guint64           *exact);

G_END_DECLS
