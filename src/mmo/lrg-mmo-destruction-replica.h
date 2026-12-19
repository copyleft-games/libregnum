/* lrg-mmo-destruction-replica.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMmoDestructionReplica: the client side of authoritative destruction
 * replication. Bound to the client's own #LrgDestructionWorld, which
 * holds the same destructibles under the same ids as the server's (both
 * built from the same level), it takes the pages an
 * #LrgMmoDestructionReplicator builds, treats them as untrusted network
 * input, and applies their damage events and state snapshots so each
 * destructible follows the server's copy revision by revision.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-world.h"

G_BEGIN_DECLS

#define LRG_TYPE_MMO_DESTRUCTION_REPLICA (lrg_mmo_destruction_replica_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMmoDestructionReplica, lrg_mmo_destruction_replica, LRG, MMO_DESTRUCTION_REPLICA, GObject)

/**
 * lrg_mmo_destruction_replica_new:
 * @world: the client's destruction world
 * @zone: the zone id the server's replicator uses (1 to 128 bytes of
 *   UTF-8)
 *
 * Creates a replica for @world. Every destructible is taken to be in
 * its level-load state (revision 0). One thread owns a replica and its
 * world.
 *
 * Returns: (transfer full) (nullable): a replica, or %NULL for an
 *   invalid zone
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgMmoDestructionReplica *
lrg_mmo_destruction_replica_new (LrgDestructionWorld *world,
                                 const gchar         *zone);

/**
 * lrg_mmo_destruction_replica_get_world:
 * @self: a replica
 *
 * Returns: (transfer none): the client's world
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_mmo_destruction_replica_get_world (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_get_zone:
 * @self: a replica
 *
 * Returns: (transfer none): the zone id pages must carry
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_mmo_destruction_replica_get_zone (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_apply_page:
 * @self: a replica
 * @page: a %LRG_MMO_DESTRUCTION_PAGE_TYPE page from the server
 * @sequence: (out) (optional): the sequence to acknowledge to the server
 * @error: (nullable): return location for a #GError
 *
 * Applies one page. The whole page is checked before anything changes:
 * its type and normal form, protocol version, zone, counts, ids (known
 * to the world, no id twice), each update's payload checksum, kind,
 * sizes and revisions (events must start exactly at the revision this
 * replica holds; a snapshot must be newer), and every damage event
 * record (size, magic, checksum, field ranges). Then removals are
 * applied, then the updates in page order: events go to their one
 * destructible with lrg_destructible_apply_damage(), in order;
 * snapshots are loaded with lrg_destructible_load_snapshot(). When an
 * event or a load fails, every destructible the page touched is put
 * back as it was. A refused page changes nothing: not the world, not
 * the revisions, not the sequence.
 *
 * A page of version %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS may
 * carry one part of a snapshot sent in parts (0.24.1). A part at offset
 * 0 starts a transfer and drops the one that was open (the replica
 * holds one at a time); a later part must continue the open transfer
 * exactly (same destructible, revision, tick, total size and checksum,
 * at the offset reached), or the page is refused. The parts are only
 * kept; with the last one the snapshot is checked against its checksum
 * and loaded like any snapshot. Until then the destructible, its
 * revision and what may be applied to it are unchanged. A removal or
 * any other update of that destructible, and
 * lrg_mmo_destruction_replica_reset(), drop the open transfer.
 *
 * A page whose sequence was already applied (the acknowledgement was
 * lost and the server sent it again) succeeds without doing anything
 * and reports its sequence again.
 *
 * Signals (#LrgMmoDestructionReplica::removed,
 * #LrgMmoDestructionReplica::damaged,
 * #LrgMmoDestructionReplica::snapshot-applied) are emitted after the
 * whole page is in.
 *
 * Returns: %TRUE when the page was applied or was a duplicate; %FALSE
 *   with %G_IO_ERROR_INVALID_DATA (malformed, wrong version or zone,
 *   revision mismatch, bad checksum), %G_IO_ERROR_NOT_FOUND (an unknown
 *   destructible id) or the error of the destructible that refused an
 *   event or a snapshot
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replica_apply_page (LrgMmoDestructionReplica  *self,
                                        GVariant                  *page,
                                        guint64                   *sequence,
                                        GError                   **error);

/**
 * lrg_mmo_destruction_replica_apply_bytes:
 * @self: a replica
 * @bytes: the serialized page as received
 * @sequence: (out) (optional): the sequence to acknowledge to the server
 * @error: (nullable): return location for a #GError
 *
 * Wraps received bytes in an untrusted %LRG_MMO_DESTRUCTION_PAGE_TYPE
 * variant and applies it with lrg_mmo_destruction_replica_apply_page().
 * The server side of the pair is g_variant_get_data_as_bytes().
 *
 * Returns: %TRUE when the page was applied or was a duplicate
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replica_apply_bytes (LrgMmoDestructionReplica  *self,
                                         GBytes                    *bytes,
                                         guint64                   *sequence,
                                         GError                   **error);

/**
 * lrg_mmo_destruction_replica_get_revision:
 * @self: a replica
 * @id: a destructible id
 *
 * Returns: the server revision this replica's copy of @id is at; 0 when
 *   no page changed it yet
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_mmo_destruction_replica_get_revision (LrgMmoDestructionReplica *self,
                                          const gchar              *id);

/**
 * lrg_mmo_destruction_replica_get_last_sequence:
 * @self: a replica
 *
 * Returns: the sequence of the last page applied, 0 before the first
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_mmo_destruction_replica_get_last_sequence (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_get_server_tick:
 * @self: a replica
 *
 * Returns: the server world's tick when the last applied page was built
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_mmo_destruction_replica_get_server_tick (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_reset:
 * @self: a replica
 *
 * Forgets every revision, the last sequence and the parts of a snapshot
 * transfer that was not complete (a reconnect, a server
 * restart, a new stream). The world is not touched: put it back to the
 * level-load state first, with lrg_destruction_world_restore_all() or
 * by loading the level again.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replica_reset (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_get_counters:
 * @self: a replica
 * @pages: (out) (optional): pages applied (duplicates are not counted)
 * @events: (out) (optional): damage events applied
 * @snapshots: (out) (optional): snapshots loaded
 * @rejected: (out) (optional): pages refused
 *
 * The work done since creation. The counters only grow.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replica_get_counters (LrgMmoDestructionReplica *self,
                                          guint64                  *pages,
                                          guint64                  *events,
                                          guint64                  *snapshots,
                                          guint64                  *rejected);

/**
 * lrg_mmo_destruction_replica_get_transfer:
 * @self: a replica
 * @id: (out) (optional) (transfer none) (nullable): the destructible
 *   whose snapshot is arriving in parts (owned by the replica, valid
 *   until the next page or reset), or %NULL
 * @received: (out) (optional): the bytes kept so far
 * @total: (out) (optional): the snapshot's size
 *
 * Reports the snapshot transfer in parts that is open, if any (for a
 * progress display, and to see that a reset dropped it). Nothing of an
 * open transfer has been applied to the world.
 *
 * Returns: %TRUE while a transfer is open
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replica_get_transfer (LrgMmoDestructionReplica  *self,
                                          const gchar              **id,
                                          guint64                   *received,
                                          guint64                   *total);

G_END_DECLS
