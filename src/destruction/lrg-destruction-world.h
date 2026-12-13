/* lrg-destruction-world.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionWorld: routes damage to every destructible it reaches.
 * Destructibles of any kind (meshes, structures, terrain, pixel terrain,
 * tilemaps, voxel worlds) register here; one event — a rocket, a
 * cannonball, a falling slab — is delivered to all of them in a fixed
 * order. Events can be applied at once or queued (safe from physics
 * signal handlers) and drained on the fixed step within a budget.
 * Contacts on bound dynamics bodies become impact events. The world
 * keeps the tick, an optional event log for replays and networking, and
 * owns the debris manager; it is #LrgSimStateful and #LrgSaveable.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-damage-event.h"
#include "lrg-destructible.h"
#include "lrg-debris-manager.h"
#include "../physics/lrg-dynamics.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTION_WORLD (lrg_destruction_world_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructionWorld, lrg_destruction_world, LRG, DESTRUCTION_WORLD, GObject)

/**
 * lrg_destruction_world_new:
 *
 * Creates an empty world: no dynamics, contact damage on (threshold
 * 50 N·s), no event budget, recording off, 16 m index cells.
 *
 * Returns: (transfer full): a new #LrgDestructionWorld
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_destruction_world_new (void);

/**
 * lrg_destruction_world_set_dynamics:
 * @self: an #LrgDestructionWorld
 * @dynamics: (nullable): the 3D physics world debris lives in
 *
 * Sets the dynamics world, also on the debris manager. Contact damage
 * listens to its #LrgDynamicsWorld::contact-added signal. Changing it
 * detaches every destructible while the old world is current (they
 * remove their bodies from it; pieces in flight are lost), clears the
 * debris and attaches everything again to the new world.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_set_dynamics (LrgDestructionWorld *self,
                                    LrgDynamicsWorld    *dynamics);

/**
 * lrg_destruction_world_get_dynamics:
 * @self: an #LrgDestructionWorld
 *
 * Returns: (transfer none) (nullable): the dynamics world
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsWorld *
lrg_destruction_world_get_dynamics (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_get_debris_manager:
 * @self: an #LrgDestructionWorld
 *
 * Returns: (transfer none): the world's debris manager
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDebrisManager *
lrg_destruction_world_get_debris_manager (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_add:
 * @self: an #LrgDestructionWorld
 * @destructible: a destructible (the world takes a reference)
 * @error: (nullable): return location for a #GError
 *
 * Registers a destructible and calls its attach hook. Destructibles are
 * served in the order they were added.
 *
 * Returns: %TRUE on success, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE when its id is taken or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an empty id
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_world_add (LrgDestructionWorld  *self,
                           LrgDestructible      *destructible,
                           GError              **error);

/**
 * lrg_destruction_world_remove:
 * @self: an #LrgDestructionWorld
 * @destructible: a registered destructible
 *
 * Unregisters it (calling its detach hook) and unbinds its bodies. Its
 * debris stays managed.
 *
 * Returns: %TRUE when it was registered
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_world_remove (LrgDestructionWorld *self,
                              LrgDestructible     *destructible);

/**
 * lrg_destruction_world_get_count:
 * @self: an #LrgDestructionWorld
 *
 * Returns: the number of registered destructibles
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_world_get_count (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_get_nth:
 * @self: an #LrgDestructionWorld
 * @index: an index below lrg_destruction_world_get_count()
 *
 * Returns: (transfer none) (nullable): the destructible at @index in
 *   registration order
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructible *
lrg_destruction_world_get_nth (LrgDestructionWorld *self,
                               guint                index);

/**
 * lrg_destruction_world_lookup:
 * @self: an #LrgDestructionWorld
 * @id: a destructible id
 *
 * Returns: (transfer none) (nullable): the destructible with @id
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructible *
lrg_destruction_world_lookup (LrgDestructionWorld *self,
                              const gchar         *id);

/**
 * lrg_destruction_world_query_box:
 * @self: an #LrgDestructionWorld
 * @min: (array fixed-size=3): box minimum
 * @max: (array fixed-size=3): box maximum
 *
 * Finds the destructibles whose bounds overlap the box (2D ones in XY
 * only), through the world's grid index.
 *
 * Returns: (transfer container) (element-type LrgDestructible): the
 *   matches in registration order
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *
lrg_destruction_world_query_box (LrgDestructionWorld *self,
                                 const gdouble       *min,
                                 const gdouble       *max);

/**
 * lrg_destruction_world_apply_damage:
 * @self: an #LrgDestructionWorld
 * @event: the event
 * @error: (nullable): return location for a #GError
 *
 * Delivers @event now to every destructible it reaches, in registration
 * order, stamping it with the current tick and recording it when
 * recording is on. Emits #LrgDestructionWorld::damaged for each
 * destructible that changed. Do not call this from a physics signal
 * handler; use lrg_destruction_world_queue_damage() there.
 *
 * Returns: the number of destructibles that changed. An invalid event
 *   returns 0 with %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT. When a
 *   destructible fails, the others still get the event: the count of
 *   those that changed is returned and @error holds the first failure
 *   (so check @error, not only the count)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_world_apply_damage (LrgDestructionWorld   *self,
                                    const LrgDamageEvent  *event,
                                    GError               **error);

/**
 * lrg_destruction_world_queue_damage:
 * @self: an #LrgDestructionWorld
 * @event: the event (copied)
 * @error: (nullable): return location for a #GError
 *
 * Queues an event for the next lrg_destruction_world_step(). Safe to
 * call anywhere, including physics signal handlers.
 *
 * Returns: %TRUE when queued, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an invalid event
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_world_queue_damage (LrgDestructionWorld   *self,
                                    const LrgDamageEvent  *event,
                                    GError               **error);

/**
 * lrg_destruction_world_get_pending_count:
 * @self: an #LrgDestructionWorld
 *
 * Returns: the number of queued events
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_world_get_pending_count (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_step:
 * @self: an #LrgDestructionWorld
 * @dt: the fixed step in seconds (>= 0)
 *
 * One fixed step: applies queued events (at most the event budget, in
 * queue order; the rest wait), steps every destructible in registration
 * order, updates the debris manager (with the viewer position) and
 * advances the tick.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_step (LrgDestructionWorld *self,
                            gdouble              dt);

/**
 * lrg_destruction_world_get_tick:
 * @self: an #LrgDestructionWorld
 *
 * Returns: the number of completed steps
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_destruction_world_get_tick (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_set_viewer:
 * @self: an #LrgDestructionWorld
 * @position: (array fixed-size=3) (nullable): the camera position, or
 *   %NULL for none
 *
 * Sets the position debris culling measures from. Culling removes
 * bodies, so it is simulation state: a viewer that differs between peers
 * (each player's own camera) makes their checksums differ. Networked
 * and replayed games leave #LrgDebrisManager:cull-distance at 0 or use a
 * viewer every peer agrees on.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_set_viewer (LrgDestructionWorld *self,
                                  const gdouble       *position);

/**
 * lrg_destruction_world_bind_body:
 * @self: an #LrgDestructionWorld
 * @body_id: a dynamics body
 * @destructible: the registered destructible that body is part of
 *
 * Routes contacts on @body_id to @destructible: with contact damage on,
 * a contact whose normal impulse reaches the threshold queues an impact
 * event at the contact point aimed at @destructible's material.
 * Rebinding a body replaces the old binding.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_bind_body (LrgDestructionWorld *self,
                                 guint                body_id,
                                 LrgDestructible     *destructible);

/**
 * lrg_destruction_world_unbind_body:
 * @self: an #LrgDestructionWorld
 * @body_id: a bound body
 *
 * Returns: %TRUE when the body was bound
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_world_unbind_body (LrgDestructionWorld *self,
                                   guint                body_id);

/**
 * lrg_destruction_world_get_body_owner:
 * @self: an #LrgDestructionWorld
 * @body_id: a dynamics body
 *
 * Returns: (transfer none) (nullable): the destructible the body is bound
 *   to
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructible *
lrg_destruction_world_get_body_owner (LrgDestructionWorld *self,
                                      guint                body_id);

/**
 * lrg_destruction_world_set_recording:
 * @self: an #LrgDestructionWorld
 * @recording: whether to log applied events
 *
 * Turns the event log on or off. The log holds every applied event with
 * its tick, so feeding the same log to a fresh copy of the level
 * reproduces the same destruction.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_set_recording (LrgDestructionWorld *self,
                                     gboolean             recording);

/**
 * lrg_destruction_world_get_log:
 * @self: an #LrgDestructionWorld
 *
 * Returns: (transfer none) (element-type LrgDamageEvent): the applied
 *   events in order
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *
lrg_destruction_world_get_log (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_clear_log:
 * @self: an #LrgDestructionWorld
 *
 * Empties the event log.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_clear_log (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_restore_all:
 * @self: an #LrgDestructionWorld
 *
 * Restores every destructible, clears the queue and the debris and
 * resets the tick to 0 (a level restart, leaving play-in-editor).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_world_restore_all (LrgDestructionWorld *self);

/**
 * lrg_destruction_world_checksum:
 * @self: an #LrgDestructionWorld
 *
 * A 64-bit checksum of the world's simulation state (tick, queue,
 * debris, every destructible). Two peers that applied the same events
 * have the same checksum.
 *
 * Returns: the checksum
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_destruction_world_checksum (LrgDestructionWorld *self);

G_END_DECLS
