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

G_END_DECLS
