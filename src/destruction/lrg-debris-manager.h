/* lrg-debris-manager.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDebrisManager: keeps the loose pieces destruction throws into an
 * LrgDynamicsWorld under control. Every piece has an owner (the id of
 * the destructible it came from) and a tag (the owner's index for it);
 * the manager ages pieces, freezes the ones that settled, fades and
 * removes the ones past their lifetime or too far from the viewer, and
 * evicts the oldest when over budget. Removal order depends only on
 * piece ids and simulated time, so it is deterministic.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "../physics/lrg-dynamics.h"

G_BEGIN_DECLS

#define LRG_TYPE_DEBRIS_MANAGER (lrg_debris_manager_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDebrisManager, lrg_debris_manager, LRG, DEBRIS_MANAGER, GObject)

/**
 * lrg_debris_manager_new:
 *
 * Creates a manager with a budget of 256 pieces, a 1 s fade, a 2 s
 * freeze delay and no distance culling.
 *
 * Returns: (transfer full): a new #LrgDebrisManager
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDebrisManager *
lrg_debris_manager_new (void);

/**
 * lrg_debris_manager_set_dynamics:
 * @self: an #LrgDebrisManager
 * @dynamics: (nullable): the world the pieces' bodies live in
 *
 * Sets the dynamics world. Without one the manager only keeps time
 * (pieces never settle, cull or lose their bodies).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_debris_manager_set_dynamics (LrgDebrisManager *self,
                                 LrgDynamicsWorld *dynamics);

/**
 * lrg_debris_manager_get_dynamics:
 * @self: an #LrgDebrisManager
 *
 * Returns: (transfer none) (nullable): the dynamics world
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsWorld *
lrg_debris_manager_get_dynamics (LrgDebrisManager *self);

/**
 * lrg_debris_manager_add_piece:
 * @self: an #LrgDebrisManager
 * @body_id: the piece's dynamics body (the manager removes it later)
 * @volume: the piece's volume in m³ (m² in 2D), >= 0
 * @lifetime: seconds before it fades (0 = no lifetime)
 * @owner_id: the id of the destructible it came from
 * @tag: the owner's index of the piece
 *
 * Starts managing a piece. Over budget, the oldest pieces are removed
 * at the next lrg_debris_manager_update().
 *
 * Returns: the piece id (>= 1), unique for the manager's life
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_add_piece (LrgDebrisManager *self,
                              guint             body_id,
                              gdouble           volume,
                              gdouble           lifetime,
                              const gchar      *owner_id,
                              guint             tag);

/**
 * lrg_debris_manager_remove_piece:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 * @remove_body: whether to also remove its body from the dynamics world
 *
 * Stops managing a piece, emitting #LrgDebrisManager::piece-removed
 * first.
 *
 * Returns: %TRUE when the piece existed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_debris_manager_remove_piece (LrgDebrisManager *self,
                                 guint             piece_id,
                                 gboolean          remove_body);

/**
 * lrg_debris_manager_remove_owner:
 * @self: an #LrgDebrisManager
 * @owner_id: a destructible id
 *
 * Removes every piece of @owner_id and their bodies (a restore).
 *
 * Returns: the number of pieces removed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_remove_owner (LrgDebrisManager *self,
                                 const gchar      *owner_id);

/**
 * lrg_debris_manager_clear:
 * @self: an #LrgDebrisManager
 *
 * Removes every piece and its body.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_debris_manager_clear (LrgDebrisManager *self);

/**
 * lrg_debris_manager_update:
 * @self: an #LrgDebrisManager
 * @dt: the fixed step in seconds (>= 0)
 * @viewer: (array fixed-size=3) (nullable): the camera position for
 *   distance culling, or %NULL
 *
 * Ages every piece; freezes pieces asleep for the freeze delay
 * (#LrgDebrisManager::piece-settled); fades and removes pieces past
 * their lifetime; removes pieces beyond the cull distance from @viewer
 * and pieces whose body left the dynamics world; then removes the
 * oldest pieces until the count fits the budget.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_debris_manager_update (LrgDebrisManager *self,
                           gdouble           dt,
                           const gdouble    *viewer);

/**
 * lrg_debris_manager_get_piece_count:
 * @self: an #LrgDebrisManager
 *
 * Returns: the number of managed pieces
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_get_piece_count (LrgDebrisManager *self);

/**
 * lrg_debris_manager_get_piece_ids:
 * @self: an #LrgDebrisManager
 *
 * Returns: (transfer full) (element-type guint): every piece id,
 *   ascending
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_debris_manager_get_piece_ids (LrgDebrisManager *self);

/**
 * lrg_debris_manager_has_piece:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: %TRUE while the piece is managed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_debris_manager_has_piece (LrgDebrisManager *self,
                              guint             piece_id);

/**
 * lrg_debris_manager_find_piece:
 * @self: an #LrgDebrisManager
 * @owner_id: a destructible id
 * @tag: the owner's index of a piece
 *
 * Returns: the id of the piece with that owner and tag, or 0
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_find_piece (LrgDebrisManager *self,
                               const gchar      *owner_id,
                               guint             tag);

/**
 * lrg_debris_manager_rebind_piece:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 * @body_id: the piece's body now
 *
 * Gives a piece a new body and keeps everything else (id, age, sleep
 * time, owner, tag). Owners call it when they recreate a piece's body
 * after a state load: body ids are not state, and re-adding the piece
 * would restart its age and give it a new id, so a run that loaded would
 * no longer match one that did not.
 *
 * Returns: %TRUE if the piece exists
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_debris_manager_rebind_piece (LrgDebrisManager *self,
                                          guint             piece_id,
                                          guint             body_id);

/**
 * lrg_debris_manager_get_piece_body:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Body ids are not part of the manager's state: after a load a piece
 * keeps the body it had (same id) or reads %G_MAXUINT until its owner
 * rebuilds the body and hands it over with
 * lrg_debris_manager_rebind_piece(). With a dynamics world a piece without a live body is dropped at
 * the next lrg_debris_manager_update().
 *
 * Returns: the piece's body id, or %G_MAXUINT for an unknown piece or
 *   one without a body
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_get_piece_body (LrgDebrisManager *self,
                                   guint             piece_id);

/**
 * lrg_debris_manager_get_piece_owner:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: (transfer none) (nullable): the owner id, or %NULL for an
 *   unknown piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_debris_manager_get_piece_owner (LrgDebrisManager *self,
                                    guint             piece_id);

/**
 * lrg_debris_manager_get_piece_tag:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: the owner's tag, or %G_MAXUINT for an unknown piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_debris_manager_get_piece_tag (LrgDebrisManager *self,
                                  guint             piece_id);

/**
 * lrg_debris_manager_get_piece_volume:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: the volume given when added, or 0 for an unknown piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_debris_manager_get_piece_volume (LrgDebrisManager *self,
                                     guint             piece_id);

/**
 * lrg_debris_manager_get_piece_age:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: seconds since it was added, or -1 for an unknown piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_debris_manager_get_piece_age (LrgDebrisManager *self,
                                  guint             piece_id);

/**
 * lrg_debris_manager_get_piece_fade:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * The opacity to draw the piece with: 1 until its lifetime ends, then
 * falling to 0 over the fade time.
 *
 * Returns: the opacity (0 .. 1), 0 for an unknown piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_debris_manager_get_piece_fade (LrgDebrisManager *self,
                                   guint             piece_id);

/**
 * lrg_debris_manager_is_piece_settled:
 * @self: an #LrgDebrisManager
 * @piece_id: a piece id
 *
 * Returns: %TRUE once the piece was frozen after resting
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_debris_manager_is_piece_settled (LrgDebrisManager *self,
                                     guint             piece_id);

/**
 * lrg_debris_manager_get_total_volume:
 * @self: an #LrgDebrisManager
 *
 * Returns: the summed volume of every managed piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_debris_manager_get_total_volume (LrgDebrisManager *self);

/**
 * LRG_DEBRIS_OWNER_STATE_VERSION:
 *
 * The version written into the block of
 * lrg_debris_manager_save_owner() by default. A change of its layout
 * bumps it. It is 2 since 0.24.1 (piece ids and the id counter were
 * added). With #LrgDebrisManager:cross-owner-order set the block is
 * version 3 (0.24.2: version 2 and, after the records, the pieces of
 * the other owners). lrg_debris_manager_load_owner() loads versions 1
 * (0.18.0 to 0.24.0), 2 and 3 and refuses every other.
 *
 * Since: 0.18
 */
#define LRG_DEBRIS_OWNER_STATE_VERSION (2)

/**
 * lrg_debris_manager_save_owner:
 * @self: an #LrgDebrisManager
 * @owner_id: an owner (a destructible id)
 *
 * The records of one owner's pieces, oldest first, as a self-contained
 * block: the manager's id counter, then per piece its id, tag, volume,
 * lifetime, age, sleep time and settled flag. The id is the piece's
 * place among the pieces of ALL owners: the manager works in id order
 * (settling, removals, the budget), so a manager that loads the blocks
 * of every owner, in any order, holds the pieces in the sender's order
 * and numbers later pieces as the sender does (0.24.1; blocks of 0.18.0
 * to 0.24.0 had neither ids nor the counter). No body handles are
 * written (allocation details of a dynamics world); the pose and
 * velocities of a piece's body are the owner's to save. An owner
 * without pieces gives a valid, empty block.
 *
 * This is what a destructible puts into its snapshot
 * (lrg_destructible_save_snapshot()) so that another process continues
 * its debris where this one is. It is separate from the manager's
 * #LrgSimStateful state, whose layout and checksum it does not change.
 *
 * Layout (little-endian): magic "LRDO" (u32), version (u32, 2), count
 * (u32), the id the manager's next piece gets (u32), then per piece, in
 * ascending id order, id (u32), tag (u32), volume, lifetime, age, sleep
 * time (f64 each), settled (u8); last a 64-bit FNV-1a of everything
 * before it. 24 bytes plus 41 a piece. Version 1 is the same without
 * the next id and the ids: 20 bytes plus 37 a piece.
 *
 * With #LrgDebrisManager:cross-owner-order set (0.24.2) the block is
 * version 3: version 2's header and records, then, before the checksum,
 * every other owner that has pieces, in the order of each owner's
 * oldest piece: the owner count (u32), and per owner its name (u32
 * length and the bytes), its piece count (u32), per piece in ascending
 * id order a record as above (41 bytes) and a flag (u8, 1 when its body
 * follows), per flagged piece its body as the dynamics world holds it
 * (centre of mass and orientation as stored, linear and angular
 * velocity: 13 f32; quiet substeps u32, asleep u8, frozen u8: 58
 * bytes), and the dynamics world's contact state of the flagged bodies
 * (u32 length and the bytes; length 0 when none is flagged). A receiver
 * that loaded those owners' blocks at an earlier tick and stepped since
 * is put right by it (see lrg_debris_manager_load_owner()). Off (the
 * default) the block is byte for byte what 0.24.1 wrote.
 *
 * Returns: (transfer full): the block
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_debris_manager_save_owner (LrgDebrisManager *self,
                               const gchar      *owner_id);

/**
 * lrg_debris_manager_check_owner_state:
 * @bytes: (nullable): a block from lrg_debris_manager_save_owner(),
 *   untrusted (%NULL is refused like an empty block)
 * @n_pieces: (out) (optional): how many piece records it holds
 * @error: (nullable): return location for a #GError
 *
 * Validates a block (version 1, 2 or 3) without loading it: the exact
 * length for its count, magic, version, checksum, finite non-negative
 * times and volumes, no tag twice and, in versions 2 and 3, a non-zero
 * id counter and ids that are non-zero, strictly ascending and below
 * it. In version 3 also the other owners: every name once, at least one
 * piece each, records under the same rules, no id twice in the whole
 * block, a body for exactly the flagged pieces (finite, the orientation
 * a rotation) and a contact state the dynamics world accepts for them.
 * A block that passes cannot make
 * lrg_debris_manager_load_owner() fail, which lets an owner check the
 * debris part of its snapshot before it changes anything else.
 *
 * Returns: %TRUE for a valid block, %FALSE with
 *   %G_IO_ERROR_INVALID_DATA
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_debris_manager_check_owner_state (GBytes  *bytes,
                                      guint   *n_pieces,
                                      GError **error);

/**
 * lrg_debris_manager_load_owner:
 * @self: an #LrgDebrisManager
 * @owner_id: the owner the records are loaded for
 * @bytes: a block from lrg_debris_manager_save_owner(), untrusted
 * @error: (nullable): return location for a #GError
 *
 * Makes the manager's pieces of @owner_id those of the block. The block
 * is validated first (lrg_debris_manager_check_owner_state()); a
 * refused block changes nothing. Then, matching by tag:
 *
 * - a piece the manager already has for (@owner_id, tag) keeps its body
 *   and takes the record's id, volume, lifetime, age, sleep time and
 *   settled flag;
 * - a record without a piece becomes a new piece under the record's id
 *   with no body (lrg_debris_manager_get_piece_body() gives
 *   %G_MAXUINT): the owner hands it the rebuilt body with
 *   lrg_debris_manager_rebind_piece() before the next
 *   lrg_debris_manager_update(), which removes pieces whose body is not
 *   in the dynamics world;
 * - a piece of @owner_id the block does not have is dropped. Its body
 *   is not removed from the dynamics world: bodies are the owner's,
 *   which rebuilds them when it loads its own state.
 *
 * The ids are the sender's (0.24.1), and so is the id counter: the next
 * piece gets the id the sender's next piece gets, unless a piece of
 * another owner is above that. A piece of another owner that holds an
 * id the block gives to @owner_id is renumbered above every id in use
 * (the sender says the id is not that piece's; the block of its own
 * owner gives it the right one). Nothing else of other owners' pieces
 * changes with a version 2 block. After the blocks of all owners of one
 * moment are loaded, in any order, the manager holds the sender's
 * pieces under the sender's ids: its #LrgSimStateful state is the
 * sender's byte for byte, and its updates freeze, remove and evict in
 * the sender's order.
 *
 * #LrgDebrisManager::piece-removed is emitted, after the whole load,
 * for every id that no longer names the piece it named: dropped pieces
 * and renumbered ones (whose bodies live on). Look a piece up again
 * with lrg_debris_manager_find_piece(), not by an id from before the
 * load.
 *
 * A version 3 block (written with #LrgDebrisManager:cross-owner-order,
 * 0.24.2) also says where the pieces of the OTHER owners stand, for a
 * manager that loaded those owners at an earlier tick and stepped
 * since. An owner whose pieces came from a version 2 or 3 block is
 * followed: its pieces are the sender's. A piece of another owner that
 * the block names (owner and tag) takes the sender's id and, when its
 * owner is followed, the sender's record. A piece of a followed owner
 * that the block does not name, with an id below the sender's counter,
 * was removed by the sender since (its budget evicted it): it is
 * removed, announced with #LrgDebrisManager::piece-removed, and its
 * body leaves the dynamics world. Pieces of owners that are not
 * followed are never removed. Last, for each followed owner whose
 * listed pieces are all here with their bodies, every body that is not
 * the sender's to the bit gets the sender's pose, velocities and rest,
 * and the dynamics world's contact state of those bodies is loaded
 * (ranks, sleep groups, manifolds). After the block of the last owner
 * is loaded, each from its own tick, the manager's state, every piece's
 * body and the order of every later removal, freeze and eviction are
 * the sender's; docs/modules/destruction/debris.org says what is not.
 *
 * A version 1 block (0.18.0 to 0.24.0) has no ids and is loaded as
 * those versions loaded it: a piece the manager has keeps its id, new
 * pieces take the manager's next ids in the block's order, dropped
 * pieces are announced one by one while they are still held, and the
 * order among different owners' pieces is the order the blocks were
 * loaded in.
 *
 * Bodies are never created or frozen here, and only a version 3 block
 * removes any (those of the evicted pieces above); a rebuilt body's
 * rest (asleep, frozen) is part of the owner's state.
 *
 * Returns: %TRUE when the records were loaded, %FALSE with
 *   %G_IO_ERROR_INVALID_DATA for a block that is truncated, garbled, of
 *   another version or inconsistent
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_debris_manager_load_owner (LrgDebrisManager  *self,
                               const gchar       *owner_id,
                               GBytes            *bytes,
                               GError           **error);

G_END_DECLS
