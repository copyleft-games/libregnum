/* lrg-life-replicator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLifeReplicator and LrgLifeReplica: the creatures of a server on the machines of its
 * players. Only what can be seen of them is sent.
 *
 * docs/modules/life/multiplayer.org has the rules and the bytes.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../mmo/lrg-mmo-replicator.h"
#include "lrg-life.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIFE_REPLICATOR (lrg_life_replicator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLifeReplicator, lrg_life_replicator, LRG, LIFE_REPLICATOR, GObject)

/**
 * lrg_life_replicator_new:
 * @life: the creatures of the server
 * @pages: what builds the pages of the players; it may hold other things of the game, too
 * @zone: the zone of @pages that they are in
 * @first_id: a creature has this and its own number for its entity ID in @pages; the
 *   4,294,967,295 IDs after it belong to creatures
 *
 * Returns: (transfer full): a new #LrgLifeReplicator
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgLifeReplicator * lrg_life_replicator_new (LrgLife          *life,
                                             LrgMmoReplicator *pages,
                                             const gchar      *zone,
                                             guint64           first_id);

/**
 * lrg_life_replicator_update:
 * @self: an #LrgLifeReplicator
 * @seconds: how long the last call is ago
 * @error: return location for a #GError
 *
 * Publishes who changed so that the guests would have it wrong by more than some
 * centimetres. Ten times a second is enough. Then build the pages of the players with
 * lrg_mmo_replicator_build_page().
 *
 * Returns: %FALSE when one could not be published; the next call tries again
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_replicator_update (LrgLifeReplicator  *self,
                                     gdouble             seconds,
                                     GError            **error);

/**
 * lrg_life_replicator_set_hidden:
 * @self: an #LrgLifeReplicator
 * @id: a creature
 * @hidden: whether no player is to know that it is there
 *
 * For one that lies in wait, and for the players themselves, when the game sends those
 * by itself. From the next lrg_life_replicator_update() on.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_life_replicator_set_hidden (LrgLifeReplicator *self,
                                     guint              id,
                                     gboolean           hidden);

#define LRG_TYPE_LIFE_REPLICA (lrg_life_replica_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLifeReplica, lrg_life_replica, LRG, LIFE_REPLICA, GObject)

/**
 * lrg_life_replica_new:
 * @life: the creatures of this machine, of a level those of its #LrgLifeComponent
 * @first_id: as the server has it
 *
 * For as long as it lives, @life is told by the server who is there and what they do:
 * nobody in it thinks, needs or smells anything, and lrg_life_hurt(), lrg_life_send() and
 * lrg_life_set_need() do nothing. Those that the server has not told of are away. A life
 * has one of them. Whom the game itself puts with lrg_life_put(), as its player, or whose
 * `creature3d` is `guided`, stays the game's.
 *
 * Returns: (transfer full): a new #LrgLifeReplica
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgLifeReplica * lrg_life_replica_new (LrgLife *life,
                                       guint64  first_id);

/**
 * lrg_life_replica_apply:
 * @self: an #LrgLifeReplica
 * @page: a page of lrg_mmo_replicator_build_page(), as it came from the server
 * @error: return location for a #GError
 *
 * Takes the creatures of a page in; what else is in it is left to the game. Acknowledge
 * the page to the server when this returned %TRUE. One that was there already changes
 * nothing.
 *
 * A creature of the level that has the name of one of the server is that one. One of a
 * species that nobody knows here is left out, with a warning.
 *
 * What is damaged is %G_IO_ERROR_INVALID_DATA, another version %G_IO_ERROR_NOT_SUPPORTED.
 *
 * Returns: %FALSE for something that is no page; nothing has changed then
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_life_replica_apply (LrgLifeReplica  *self,
                                 GVariant        *page,
                                 GError         **error);

/**
 * lrg_life_replica_find:
 * @self: an #LrgLifeReplica
 * @entity_id: the ID of a creature in the pages
 *
 * Returns: its number in the life of this machine, 0 when it is not in sight
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_life_replica_find (LrgLifeReplica *self,
                             guint64         entity_id);

/**
 * lrg_life_replica_get_entity:
 * @self: an #LrgLifeReplica
 * @id: a creature of this machine
 *
 * For a wish that is sent to the server, as to pet it.
 *
 * Returns: its ID in the pages, 0 when the server has not told of it
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_life_replica_get_entity (LrgLifeReplica *self,
                                     guint           id);

G_END_DECLS
