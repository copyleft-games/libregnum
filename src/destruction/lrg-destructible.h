/* lrg-destructible.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructible: the interface every breakable thing implements
 * (fractured meshes, structures, terrain, pixel terrain, tilemaps,
 * sprites, voxel worlds). An #LrgDestructionWorld routes damage events to
 * the destructibles they reach; implementations own their geometry and
 * physics and report state changes and debris through the interface's
 * signals. Every destructible is also #LrgSimStateful, so rollback,
 * replays and saves capture it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-damage-event.h"
#include "lrg-destruction-material.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE (lrg_destructible_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgDestructible, lrg_destructible, LRG, DESTRUCTIBLE, GObject)

/**
 * LrgDestructibleInterface:
 * @parent_iface: the parent interface
 * @get_destructible_id: returns a stable id, unique in its world (used to
 *   order work, derive seeds and match saved state); required
 * @get_dimension: 2D or 3D; required
 * @get_bounds: the world box of everything still standing, in doubles;
 *   required. 2D destructibles report Z as 0 .. 0
 * @get_material: the main material (nullable); optional, %NULL when
 *   unset
 * @get_state: the coarse state; required
 * @apply_damage: takes one event that reaches the destructible's bounds
 *   and fills @result (already initialised with the current state);
 *   returns %FALSE with an error only for failures (an event that does
 *   nothing is a success); required
 * @step: advances time-based work (stress solving, settling, re-meshing)
 *   by @dt seconds on the fixed step; optional
 * @restore: puts the destructible back to intact, removing its debris;
 *   required
 * @attach: called when added to @world (look up its dynamics world, debris
 *   manager); optional
 * @detach: called when removed from its world; optional
 *
 * The virtual methods of #LrgDestructible.
 *
 * Since: 0.16
 */
struct _LrgDestructibleInterface
{
	GTypeInterface parent_iface;

	/*< public >*/
	const gchar *           (*get_destructible_id) (LrgDestructible      *self);
	LrgDestructionDimension (*get_dimension)       (LrgDestructible      *self);
	void                    (*get_bounds)          (LrgDestructible      *self,
	                                                gdouble              *min,
	                                                gdouble              *max);
	LrgDestructionMaterial *(*get_material)        (LrgDestructible      *self);
	LrgDestructibleState    (*get_state)           (LrgDestructible      *self);
	gboolean                (*apply_damage)        (LrgDestructible      *self,
	                                                const LrgDamageEvent *event,
	                                                LrgDamageResult      *result,
	                                                GError              **error);
	void                    (*step)                (LrgDestructible      *self,
	                                                gdouble               dt);
	void                    (*restore)             (LrgDestructible      *self);
	void                    (*attach)              (LrgDestructible      *self,
	                                                LrgDestructionWorld  *world);
	void                    (*detach)              (LrgDestructible      *self,
	                                                LrgDestructionWorld  *world);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_destructible_get_destructible_id:
 * @self: an #LrgDestructible
 *
 * Returns: (transfer none): the stable id
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_destructible_get_destructible_id (LrgDestructible *self);

/**
 * lrg_destructible_get_dimension:
 * @self: an #LrgDestructible
 *
 * Returns: whether it is a 2D or a 3D destructible
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionDimension
lrg_destructible_get_dimension (LrgDestructible *self);

/**
 * lrg_destructible_get_bounds:
 * @self: an #LrgDestructible
 * @min: (out caller-allocates) (array fixed-size=3): box minimum
 * @max: (out caller-allocates) (array fixed-size=3): box maximum
 *
 * The world box of what still stands.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destructible_get_bounds (LrgDestructible *self,
                             gdouble         *min,
                             gdouble         *max);

/**
 * lrg_destructible_get_material:
 * @self: an #LrgDestructible
 *
 * Returns: (transfer none) (nullable): the main material
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destructible_get_material (LrgDestructible *self);

/**
 * lrg_destructible_get_state:
 * @self: an #LrgDestructible
 *
 * Returns: the coarse state
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleState
lrg_destructible_get_state (LrgDestructible *self);

/**
 * lrg_destructible_apply_damage:
 * @self: an #LrgDestructible
 * @event: the event (validated here)
 * @result: (out caller-allocates) (optional): what happened
 * @error: (nullable): return location for a #GError
 *
 * Applies one event directly, without a world. The event is validated
 * first; an event that does not reach the destructible's bounds does
 * nothing. When the state changes, #LrgDestructible::state-changed is
 * emitted. In a game, prefer lrg_destruction_world_apply_damage(): it
 * reaches every destructible at once and keeps the event log.
 *
 * Returns: %TRUE on success (also when nothing happened), %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an invalid event or the
 *   implementation's error
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destructible_apply_damage (LrgDestructible       *self,
                               const LrgDamageEvent  *event,
                               LrgDamageResult       *result,
                               GError               **error);

/**
 * lrg_destructible_step:
 * @self: an #LrgDestructible
 * @dt: the fixed step in seconds (>= 0)
 *
 * Advances time-based work. Does nothing for implementations without a
 * step.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destructible_step (LrgDestructible *self,
                       gdouble          dt);

/**
 * lrg_destructible_restore:
 * @self: an #LrgDestructible
 *
 * Puts it back to intact and removes its debris (play-in-editor resets,
 * respawning props, level restarts). Emits
 * #LrgDestructible::state-changed when the state changes.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destructible_restore (LrgDestructible *self);

/**
 * lrg_destructible_reaches:
 * @self: an #LrgDestructible
 * @event: an event
 *
 * Whether @event's box overlaps @self's bounds (in XY only for a 2D
 * destructible).
 *
 * Returns: %TRUE when the event can reach it
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destructible_reaches (LrgDestructible      *self,
                          const LrgDamageEvent *event);

/**
 * lrg_destructible_emit_state_changed:
 * @self: an #LrgDestructible
 * @old_state: the previous state
 * @new_state: the new state
 *
 * For implementations: emits #LrgDestructible::state-changed when the
 * states differ. Call it whenever the state moves outside
 * apply_damage (a collapse during a step, a restore, a state load).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destructible_emit_state_changed (LrgDestructible      *self,
                                     LrgDestructibleState  old_state,
                                     LrgDestructibleState  new_state);

/**
 * lrg_destructible_emit_debris_spawned:
 * @self: an #LrgDestructible
 * @body_id: the dynamics body of the new piece
 * @volume: the piece's volume in m³ (m² in 2D)
 * @tag: the implementation's index of the piece (chunk, tile, island)
 *
 * For implementations: emits #LrgDestructible::debris-spawned after a
 * piece was added to the dynamics world. The destruction world registers
 * it with its #LrgDebrisManager.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destructible_emit_debris_spawned (LrgDestructible *self,
                                      guint            body_id,
                                      gdouble          volume,
                                      guint            tag);

G_END_DECLS
