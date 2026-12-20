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
 * A page of version %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS
 * carries one part of a snapshot sent in parts (0.24.1); a page of
 * version %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS (0.25.1)
 * carries one or more, each of another transfer and in another slot
 * (below #LrgMmoDestructionReplica:max-open-transfers). A part at offset
 * 0 starts a transfer and drops what was open in its slot and what was
 * open for its destructible (in a version 3 page the slot is 0: with
 * the default of one transfer, the one that was open); a later part
 * must continue the open transfer of its destructible exactly (same
 * revision, tick, total size and checksum, at the offset reached), or
 * the page is refused. The parts are only kept; with the last one the
 * snapshot is checked against its checksum and loaded like any
 * snapshot. Until then the destructible, its revision and what may be
 * applied to it are unchanged. A removal or any other update of that
 * destructible, and lrg_mmo_destruction_replica_reset(), drop its open
 * transfer.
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
 * Forgets every revision, the last sequence and the parts of every
 * snapshot transfer that was not complete (a reconnect, a server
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
 * open transfer has been applied to the world. With
 * #LrgMmoDestructionReplica:max-open-transfers above 1 several can be
 * open: this reports the one in the lowest slot, and
 * lrg_mmo_destruction_replica_get_transfer_info() each of them.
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

/**
 * lrg_mmo_destruction_replica_get_protocol_version:
 * @self: a replica
 *
 * The highest page version this replica reads. Put it into the hello
 * message the game's client sends when it connects, together with
 * #LrgMmoDestructionReplica:max-open-transfers; the server passes both
 * to lrg_mmo_destruction_replicator_set_viewer_protocol(). A client
 * that sends neither (0.24.1 and older) is served pages of version
 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION only.
 *
 * Returns: %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_TRANSFERS
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_mmo_destruction_replica_get_protocol_version (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_get_n_transfers:
 * @self: a replica
 *
 * Returns: how many snapshot transfers in parts are open (at most
 *   #LrgMmoDestructionReplica:max-open-transfers)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_mmo_destruction_replica_get_n_transfers (LrgMmoDestructionReplica *self);

/**
 * lrg_mmo_destruction_replica_get_transfer_info:
 * @self: a replica
 * @index: which open transfer, from 0, in the order of their slots
 * @id: (out) (optional) (transfer none) (nullable): the destructible
 *   whose snapshot is arriving (owned by the replica, valid until the
 *   next page or reset), or %NULL
 * @revision: (out) (optional): the revision of that snapshot
 * @tick: (out) (optional): the server tick it was taken at
 * @received: (out) (optional): the bytes kept so far
 * @total: (out) (optional): the snapshot's size
 * @checksum: (out) (optional): the 64-bit FNV-1a of the whole snapshot,
 *   as its parts named it
 *
 * Reports one open transfer in full: what a progress display shows, and
 * what identifies the snapshot to the server. After a reconnect the
 * client sends these values in its hello, the server passes them to
 * lrg_mmo_destruction_replicator_resume_transfer(), and the transfer
 * goes on at @received when the server still holds that snapshot.
 *
 * Returns: %TRUE when @index names an open transfer; otherwise %FALSE
 *   with every output zero
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replica_get_transfer_info (LrgMmoDestructionReplica  *self,
                                               guint                      index,
                                               const gchar              **id,
                                               guint64                   *revision,
                                               guint64                   *tick,
                                               guint64                   *received,
                                               guint64                   *total,
                                               guint64                   *checksum);

/**
 * lrg_mmo_destruction_replica_reset_keeping_transfers:
 * @self: a replica
 *
 * lrg_mmo_destruction_replica_reset() without dropping the snapshot
 * transfers that are open: forgets every revision and the last sequence
 * (a reconnect to a server that forgot this viewer), and keeps the parts
 * received so far, so that the server can send the rest
 * (lrg_mmo_destruction_replica_get_transfer_info(),
 * lrg_mmo_destruction_replicator_resume_transfer()). The kept bytes
 * change nothing until their snapshot is complete and passes its
 * checksum; when the server starts that snapshot anew instead, its
 * first part replaces them. As for a reset, put the world back to the
 * level-load state first.
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replica_reset_keeping_transfers (LrgMmoDestructionReplica *self);

G_END_DECLS
