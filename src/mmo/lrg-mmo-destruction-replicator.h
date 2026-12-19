/* lrg-mmo-destruction-replicator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMmoDestructionReplicator: the server side of authoritative
 * destruction replication with interest management. It watches one
 * authoritative #LrgDestructionWorld, gives every destructible that
 * changed a revision and keeps the damage events that changed it; each
 * viewer gets budgeted pages holding, for the destructibles near it
 * whose revision is ahead of what the viewer acknowledged, either the
 * missing events or one full state snapshot. Late joiners and viewers
 * that were far away catch up at a bounded cost. The client side is
 * #LrgMmoDestructionReplica; the wire format and its bounds are in
 * `docs/modules/mmo/destruction-replication.org`.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-world.h"

G_BEGIN_DECLS

/**
 * LRG_MMO_DESTRUCTION_PROTOCOL_VERSION:
 *
 * The version number every page starts with. A change of the page
 * layout or of the meaning of a field bumps it; a replica refuses pages
 * of another version.
 *
 * Version 2 (0.18.0): a snapshot payload is the destructible's
 * lrg_destructible_save_snapshot() block (its state plus what it keeps
 * elsewhere: voxel chunks, debris records) instead of its bare
 * #LrgSimStateful bytes. The page layout did not change.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_PROTOCOL_VERSION (2)

/**
 * LRG_MMO_DESTRUCTION_PAGE_TYPE:
 *
 * The #GVariant type string of a page: protocol version, zone, sequence,
 * server tick, updates (destructible id, kind, base revision, revision,
 * payload checksum, payload) and removed destructible ids.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_PAGE_TYPE "(ustta(sytttay)as)"

/**
 * LRG_MMO_DESTRUCTION_UPDATE_EVENTS:
 *
 * Update kind: the payload is one or more 128-byte damage event records
 * (lrg_damage_event_to_bytes()), to apply in order to a destructible
 * that is exactly at the update's base revision.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_UPDATE_EVENTS (0)

/**
 * LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT:
 *
 * Update kind: the payload is the destructible's self-contained
 * snapshot (lrg_destructible_save_snapshot()) at the update's revision;
 * it replaces whatever the client has.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT (1)

/**
 * LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS:
 *
 * The version number of a page that carries a part of a snapshot (an
 * update of kind %LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART). The page
 * layout is that of version %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION; the
 * other number makes a replica older than 0.24.1 refuse the page whole
 * instead of misreading it. A replicator writes it only with
 * #LrgMmoDestructionReplicator:split-snapshots on, and only on the pages
 * that carry a part; every other page stays version 2, byte for byte.
 * A replica of 0.24.1 or later accepts both.
 *
 * Since: 0.24
 */
#define LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS (3)

/**
 * LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART:
 *
 * Update kind, only in pages of version
 * %LRG_MMO_DESTRUCTION_PROTOCOL_VERSION_PARTS: the payload is a header
 * of %LRG_MMO_DESTRUCTION_PART_HEADER_BYTES bytes followed by a slice of
 * a destructible's snapshot that is too large for one page. The update's
 * base is 0 and its revision is the snapshot's. The replica keeps the
 * slices and loads the snapshot, whole, when the last one arrives.
 *
 * Since: 0.24
 */
#define LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART (2)

/**
 * LRG_MMO_DESTRUCTION_PART_HEADER_BYTES:
 *
 * The size of the header a snapshot part's payload starts with, all
 * little-endian: magic `LRSP` (u32 0x5053524c), flags (u32, 0), the
 * server tick the snapshot was taken at (u64), the offset of this slice
 * in the snapshot (u64), the snapshot's total size (u64) and the 64-bit
 * FNV-1a of the whole snapshot (u64).
 *
 * Since: 0.24
 */
#define LRG_MMO_DESTRUCTION_PART_HEADER_BYTES (40)

/**
 * LRG_MMO_DESTRUCTION_PART_MAGIC:
 *
 * The first four bytes of a snapshot part's header, `LRSP`, as a
 * little-endian u32.
 *
 * Since: 0.24
 */
#define LRG_MMO_DESTRUCTION_PART_MAGIC (0x5053524cu)

/**
 * LRG_MMO_DESTRUCTION_MIN_BUDGET:
 *
 * The smallest page budget in bytes lrg_mmo_destruction_replicator_build_page()
 * accepts: room for the page header and one event of the longest id.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_MIN_BUDGET (1024)

/**
 * LRG_MMO_DESTRUCTION_MAX_BUDGET:
 *
 * The largest page budget in bytes.
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_MAX_BUDGET (64 * 1024 * 1024)

/**
 * LRG_MMO_DESTRUCTION_MAX_ID_LENGTH:
 *
 * The longest destructible id in bytes that is replicated. Destructibles
 * with longer ids are left out (their changes never reach a page).
 *
 * Since: 0.17
 */
#define LRG_MMO_DESTRUCTION_MAX_ID_LENGTH (255)

#define LRG_TYPE_MMO_DESTRUCTION_REPLICATOR (lrg_mmo_destruction_replicator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMmoDestructionReplicator, lrg_mmo_destruction_replicator, LRG, MMO_DESTRUCTION_REPLICATOR, GObject)

/**
 * lrg_mmo_destruction_replicator_new:
 * @world: the authoritative destruction world
 * @zone: the zone or instance id this world is (1 to 128 bytes of UTF-8)
 *
 * Creates a replicator bound to @world. It listens to the world's
 * #LrgDestructionWorld::damaged, #LrgDestructionWorld::state-changed and
 * #LrgDestructionWorld::event-applied signals from now on, so create it
 * before the first damage: every destructible is taken to be in its
 * level-load state (revision 0) at this moment. One thread owns a
 * replicator and its world.
 *
 * Returns: (transfer full) (nullable): a replicator, or %NULL for an
 *   invalid zone
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgMmoDestructionReplicator *
lrg_mmo_destruction_replicator_new (LrgDestructionWorld *world,
                                    const gchar         *zone);

/**
 * lrg_mmo_destruction_replicator_get_world:
 * @self: a replicator
 *
 * Returns: (transfer none): the authoritative world
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_mmo_destruction_replicator_get_world (LrgMmoDestructionReplicator *self);

/**
 * lrg_mmo_destruction_replicator_get_zone:
 * @self: a replicator
 *
 * Returns: (transfer none): the zone id written into every page
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_mmo_destruction_replicator_get_zone (LrgMmoDestructionReplicator *self);

/**
 * lrg_mmo_destruction_replicator_get_revision:
 * @self: a replicator
 * @id: a destructible id
 *
 * The revision of a destructible: 0 while it is as the level loaded it,
 * otherwise the value of the replicator's change counter when it last
 * changed. Revisions of one destructible only grow, and no two changes
 * share a revision.
 *
 * Returns: the revision, 0 for an unchanged or unknown destructible
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_mmo_destruction_replicator_get_revision (LrgMmoDestructionReplicator *self,
                                             const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_get_retained_events:
 * @self: a replicator
 * @id: a destructible id
 *
 * How many damage events are kept for a destructible: the length of the
 * unbroken run that ends at its current revision. A viewer whose
 * acknowledged revision lies on that run is sent events; any other
 * viewer needs a snapshot.
 *
 * Returns: the number of retained events
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_mmo_destruction_replicator_get_retained_events (LrgMmoDestructionReplicator *self,
                                                    const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_mark_changed:
 * @self: a replicator
 * @id: the id of a destructible registered in the world
 *
 * Tells the replicator that a destructible changed in a way no damage
 * event explains (a host edit, a part joining a structure, a load of
 * saved state). It gets a new revision that only a snapshot reaches,
 * so every viewer behind it receives a snapshot.
 *
 * Returns: %TRUE when the destructible is registered and replicable
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replicator_mark_changed (LrgMmoDestructionReplicator *self,
                                             const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_remove:
 * @self: a replicator
 * @id: the id of a destructible that left the world
 *
 * Announces that a destructible was removed from the world
 * (lrg_destruction_world_remove()). Every viewer, present and future,
 * is sent the id as a removal, before any update. Call it after
 * removing; lrg_mmo_destruction_replicator_refresh() also finds changed
 * destructibles that left without this call. Do not register another
 * destructible under a removed id while this replicator lives.
 *
 * Returns: %TRUE when the removal was recorded, %FALSE when @id is
 *   still registered, was already announced or is not replicable
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replicator_remove (LrgMmoDestructionReplicator *self,
                                       const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_refresh:
 * @self: a replicator
 *
 * Housekeeping after a server step. It (1) records a removal for every
 * changed destructible that is no longer registered and (2), with
 * #LrgMmoDestructionReplicator:track-drift on, compares the state
 * checksum of every destructible that changed recently with the
 * checksum taken right after its last event: a difference means the
 * state moved with time (pieces falling, a structure settling), so the
 * destructible gets a new revision and viewers get a snapshot (after
 * its fresh events, see #LrgMmoDestructionReplicator:event-grace). A
 * destructible whose checksum stood still over a world step is at rest
 * and no longer checked until its next change.
 *
 * Call it after every lrg_destruction_world_step(). Until a refresh
 * has found a destructible at rest, a new hit on it in a later tick is
 * not added to its retained events (something may have moved in
 * between): viewers get a snapshot instead. A world that is never
 * stepped, or whose destructibles change only when hit, turns
 * #LrgMmoDestructionReplicator:track-drift off and needs refresh() only
 * to find removals. The cost is one state checksum per destructible
 * that is not at rest.
 *
 * Returns: the number of removals and drifted destructibles found
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_mmo_destruction_replicator_refresh (LrgMmoDestructionReplicator *self);

/**
 * lrg_mmo_destruction_replicator_set_focus:
 * @self: a replicator
 * @viewer_id: a connection-scoped viewer id (not 0)
 * @id: (nullable): the destructible sent first, or %NULL to clear
 *
 * Gives a viewer's pages a focus destructible (the building the player
 * stands in, the wall they are shooting). When it changed and is in
 * range it is placed on the page before the round-robin of the others,
 * as long as it fits the budget.
 * lrg_mmo_destruction_replicator_forget() clears it.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replicator_set_focus (LrgMmoDestructionReplicator *self,
                                          guint64                      viewer_id,
                                          const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_build_page:
 * @self: a replicator
 * @viewer_id: a connection-scoped viewer id (not 0)
 * @x: viewer X
 * @y: viewer Y
 * @z: viewer Z
 * @radius: interest radius in m (finite, >= 0)
 * @budget: the page's byte budget, %LRG_MMO_DESTRUCTION_MIN_BUDGET to
 *   %LRG_MMO_DESTRUCTION_MAX_BUDGET
 * @more: (out) (optional): whether changes remain after this page
 * @error: (nullable): return location for a #GError
 *
 * Builds the viewer's next page, a %LRG_MMO_DESTRUCTION_PAGE_TYPE
 * variant. While a page is unacknowledged the same page is returned
 * (the position and budget are ignored then); a page that carries
 * nothing is the exception: it is not kept, needs no acknowledgement
 * (acknowledging it succeeds) and the next call builds anew. A page holds, in this
 * order: removed ids; then updates for destructibles whose bounds lie
 * within @radius of the viewer (2D destructibles are measured in XY)
 * and whose revision is ahead of the viewer's acknowledged one: the
 * focus, the next destructible of a round-robin over all changed
 * destructibles in range, then the rest nearest first (the most changed
 * first among equally near ones) while they fit.
 *
 * An update is the missing events when the viewer's revision lies on
 * the destructible's retained run and the events are smaller than the
 * last snapshot taken of it, otherwise a snapshot. A long run of events
 * may be split over pages (@more is then set). The serialized page never exceeds @budget
 * with one exception: a snapshot that cannot fit any page of this
 * budget is sent alone, in a page as large as the snapshot needs (at
 * most #LrgMmoDestructionReplicator:max-snapshot-bytes plus 512 bytes).
 * A new viewer is taken to hold every destructible at revision 0.
 *
 * With #LrgMmoDestructionReplicator:split-snapshots (0.24.1) there is no
 * such exception: a snapshot that fits no page of this budget, or is
 * larger than #LrgMmoDestructionReplicator:max-snapshot-bytes, travels
 * as parts (%LRG_MMO_DESTRUCTION_UPDATE_SNAPSHOT_PART) on consecutive
 * pages, none over @budget. One transfer runs per viewer at a time; the
 * bytes are those of the snapshot taken when the transfer started,
 * whatever happens to the destructible meanwhile, and the viewer's
 * baseline takes that snapshot's revision when the page with the last
 * part is acknowledged. While it runs nothing else is sent for that
 * destructible, and every second page serves the other destructibles
 * first. The transfer ends early when the destructible leaves the
 * world or the viewer's range, or the viewer is forgotten.
 *
 * Do not call this from a handler of the world's destruction signals.
 *
 * Returns: (transfer full) (nullable): the page, or %NULL with
 *   %G_IO_ERROR_INVALID_ARGUMENT or %G_IO_ERROR_NO_SPACE (too many
 *   viewers)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
GVariant *
lrg_mmo_destruction_replicator_build_page (LrgMmoDestructionReplicator  *self,
                                           guint64                       viewer_id,
                                           gdouble                       x,
                                           gdouble                       y,
                                           gdouble                       z,
                                           gdouble                       radius,
                                           guint                         budget,
                                           gboolean                     *more,
                                           GError                      **error);

/**
 * lrg_mmo_destruction_replicator_acknowledge:
 * @self: a replicator
 * @viewer_id: a viewer id
 * @sequence: the sequence of the viewer's pending page
 * @error: (nullable): return location for a #GError
 *
 * Advances the viewer's baseline by exactly the pending page's contents.
 * Only the pending sequence is accepted (and the sequence of the last
 * page when that page was empty, which changes nothing).
 *
 * Returns: %TRUE when acknowledged, %FALSE with
 *   %G_IO_ERROR_INVALID_DATA when the viewer has no pending page of that
 *   sequence
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_mmo_destruction_replicator_acknowledge (LrgMmoDestructionReplicator  *self,
                                            guint64                       viewer_id,
                                            guint64                       sequence,
                                            GError                      **error);

/**
 * lrg_mmo_destruction_replicator_forget:
 * @self: a replicator
 * @viewer_id: a viewer id
 *
 * Drops a disconnected viewer, its baseline, pending page and focus. A
 * client that reconnects starts from the level-load state again
 * (lrg_destruction_world_restore_all() and
 * lrg_mmo_destruction_replica_reset() on its side).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replicator_forget (LrgMmoDestructionReplicator *self,
                                       guint64                      viewer_id);

/**
 * lrg_mmo_destruction_replicator_get_viewer_revision:
 * @self: a replicator
 * @viewer_id: a viewer id
 * @id: a destructible id
 *
 * Returns: the revision of @id the viewer acknowledged; 0 when it never
 *   acknowledged one or is unknown
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_mmo_destruction_replicator_get_viewer_revision (LrgMmoDestructionReplicator *self,
                                                    guint64                      viewer_id,
                                                    const gchar                 *id);

/**
 * lrg_mmo_destruction_replicator_get_counters:
 * @self: a replicator
 * @pages: (out) (optional): pages built (a pending page returned again
 *   is not counted)
 * @events: (out) (optional): damage event records placed on those pages
 * @snapshots: (out) (optional): snapshots placed on those pages (one
 *   sent in parts counts once, when its first part is placed)
 * @encodings: (out) (optional): snapshots serialized
 * @bytes: (out) (optional): the serialized size of those pages
 *
 * The work done since creation. A destructible's snapshot is serialized
 * once per revision and world tick and shared by every page built in
 * that tick (a snapshot holds values that move with time, such as the
 * ages of a mesh's rubble, so a later tick's page gets a fresh one), so
 * @snapshots minus @encodings snapshots were reused. The counters only
 * grow.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mmo_destruction_replicator_get_counters (LrgMmoDestructionReplicator *self,
                                             guint64                     *pages,
                                             guint64                     *events,
                                             guint64                     *snapshots,
                                             guint64                     *encodings,
                                             guint64                     *bytes);

G_END_DECLS
