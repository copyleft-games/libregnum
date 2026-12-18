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
 * @save_snapshot: everything another process that holds the same
 *   destructible intact needs to show this one as it is now, as one
 *   self-contained block of bytes (its own state plus whatever lives
 *   outside it: voxels, debris records); optional, %NULL means the
 *   destructible's own #LrgSimStateful bytes are the snapshot. Since 0.17
 * @load_snapshot: replaces the destructible's state with a block from
 *   @save_snapshot, treating it as untrusted input: everything is
 *   validated before anything changes, and a failure changes nothing;
 *   optional, %NULL means lrg_sim_stateful_load_state(). Implement both
 *   or neither. Since 0.17
 * @occupancy: the fraction 0 .. 1 of the world box @min .. @max (always a
 *   box with a positive extent on every axis) filled by this
 *   destructible's matter as it is now, and in @material (nullable out,
 *   transfer none) the material most of that matter is made of; a 2D
 *   destructible ignores the box's Z range; optional, %NULL means "the
 *   bounds box, solid, of the main material" (see
 *   lrg_destructible_get_occupancy()). Must be a pure, deterministic
 *   read: no state change, no clock, no random numbers. Since 0.17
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

	GBytes *                (*save_snapshot)       (LrgDestructible      *self);
	gboolean                (*load_snapshot)       (LrgDestructible      *self,
	                                                GBytes               *bytes,
	                                                GError              **error);

	gdouble                 (*occupancy)           (LrgDestructible      *self,
	                                                const gdouble        *min,
	                                                const gdouble        *max,
	                                                LrgDestructionMaterial **material);

	/*< private >*/
	gpointer _reserved[5];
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

/**
 * lrg_destructible_save_snapshot:
 * @self: an #LrgDestructible
 *
 * Everything another process needs to turn its own intact copy of this
 * destructible into this one as it is now, in one self-contained block:
 * what replication sends to a late joiner. Types whose whole state is
 * their #LrgSimStateful state (the default) return exactly those bytes;
 * types with state that lives elsewhere add it (#LrgVoxelDestructible:
 * the edited voxel chunks; #LrgDestructibleMesh: its pieces' records in
 * the #LrgDebrisManager).
 *
 * A snapshot is not the rollback state: it is not part of any checksum
 * or golden, and its layout belongs to the type. It holds no pointers
 * and no body handles.
 *
 * Returns: (transfer full): the snapshot
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_destructible_save_snapshot (LrgDestructible *self);

/**
 * lrg_destructible_load_snapshot:
 * @self: an #LrgDestructible
 * @bytes: a block from lrg_destructible_save_snapshot() of the same
 *   destructible (same type, id and level) in another process
 * @error: (nullable): return location for a #GError
 *
 * Replaces the destructible's state with a snapshot. @bytes is treated
 * as untrusted input: lengths, counts, versions and values are checked
 * before anything changes, and a refused snapshot leaves the
 * destructible (and what it owns elsewhere) as it was. Like
 * lrg_sim_stateful_load_state(), it emits no
 * #LrgDestructible::state-changed of its own.
 *
 * Returns: %TRUE when the snapshot was loaded, %FALSE with the
 *   implementation's error (for the default, the error of
 *   lrg_sim_stateful_load_state())
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destructible_load_snapshot (LrgDestructible  *self,
                                GBytes           *bytes,
                                GError          **error);

/**
 * LRG_DESTRUCTIBLE_SEGMENT_STEPS:
 *
 * The most occupancy probes lrg_destructible_segment_matter() spends on
 * one destructible.
 *
 * Since: 0.18
 */
#define LRG_DESTRUCTIBLE_SEGMENT_STEPS (128)

/**
 * LRG_DESTRUCTIBLE_BLOCKING_FRACTION:
 *
 * A probe box counts as blocked when more than this share of it is
 * matter (lrg_destructible_segment_matter()).
 *
 * Since: 0.18
 */
#define LRG_DESTRUCTIBLE_BLOCKING_FRACTION (1.0e-3)

/**
 * lrg_destructible_get_occupancy:
 * @self: an #LrgDestructible
 * @min: (array fixed-size=3): the lowest corner of a world box
 * @max: (array fixed-size=3): its highest corner
 * @material: (out) (optional) (nullable) (transfer none): the material
 *   most of the matter in the box is made of, or %NULL when the box holds
 *   none (or the matter has no material)
 *
 * How much of a world box is filled by this destructible's matter as it
 * is now: 0 for air, 1 for a box that lies wholly inside solid matter.
 * Unlike lrg_destructible_get_bounds(), which only shrinks when whole
 * rows of matter are gone, this sees holes: a box inside a hole blown
 * through a wall reads 0 while the wall's bounds still span it.
 *
 * What counts as matter is each implementation's own storage (standing
 * chunks, solid tiles, pixels or voxels, the ground under a height
 * surface, the inside of a closed mesh); each type's documentation says
 * exactly what, and whether loose debris counts. A 2D destructible
 * ignores Z: the answer is the covered share of the box's XY rectangle.
 *
 * Rules the wrapper applies for every implementation: a box that is
 * inside out or not finite holds nothing; an axis of zero extent is
 * widened by 1e-9 on both sides (so a point can be asked about); a box
 * that does not overlap the bounds holds nothing (in XY only for a 2D
 * destructible); the answer is clamped to 0 .. 1. An implementation
 * without the virtual method is its bounds box, solid: the answer is the
 * share of the box inside lrg_destructible_get_bounds() and @material is
 * lrg_destructible_get_material(), unless its state is
 * %LRG_DESTRUCTIBLE_STATE_DESTROYED (then nothing is left).
 *
 * A pure read: deterministic, changes nothing, and safe to call from
 * simulation code.
 *
 * Returns: the filled fraction, 0 .. 1
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destructible_get_occupancy (LrgDestructible         *self,
                                const gdouble           *min,
                                const gdouble           *max,
                                LrgDestructionMaterial **material);

/**
 * lrg_destructible_segment_matter:
 * @self: an #LrgDestructible
 * @from: (array fixed-size=3): the start of the segment
 * @to: (array fixed-size=3): its end
 * @radius: half the width of the corridor swept along the segment
 *   (0 = a line of sight); >= 0
 * @hit_t: (out) (optional): where the first matter is met, as the
 *   segment parameter 0 .. 1 (@from + t * (@to - @from)); 0 when nothing
 *   is met
 * @thickness: (out) (optional): how much matter lies in the corridor, as
 *   a length along the segment in world units; 0 when nothing is met
 *
 * Marches a segment through the destructible's matter. The method is
 * marching over lrg_destructible_get_occupancy() rather than a second
 * "raycast" virtual method: every storage this module has (chunks,
 * tiles, pixels, voxels, height samples, closed meshes) answers a small
 * box exactly or nearly so, a march needs nothing else from an
 * implementation, and its cost is bounded; a per-type ray cast would
 * repeat the same lookups with nine sets of edge cases and still need
 * the box form for a corridor wider than a line.
 *
 * The step rule, which is all that decides the result:
 *
 * 1. The segment is clipped to the bounds box grown by @radius (the slab
 *    test; XY only for a 2D destructible). No overlap: not blocked.
 *    Let L be the length of the clipped part.
 * 2. The probe half size is h = max (@radius, L / (2 *
 *    %LRG_DESTRUCTIBLE_SEGMENT_STEPS), 1e-6): a corridor is probed with
 *    cubes as wide as itself, a line of sight with at most
 *    %LRG_DESTRUCTIBLE_SEGMENT_STEPS cubes that tile the clipped part.
 * 3. n = ceil (L / (2 h)) probes (at least 1, at most
 *    %LRG_DESTRUCTIBLE_SEGMENT_STEPS), each a cube of half size h
 *    centred on the middle of its n-th of the clipped part.
 * 4. A probe whose occupancy is above
 *    %LRG_DESTRUCTIBLE_BLOCKING_FRACTION is blocked. @hit_t is the start
 *    of the first blocked probe's part; @thickness is the sum over
 *    blocked probes of occupancy times the part's length.
 *
 * So a line of sight resolves matter and holes down to L / 128 (for a
 * wall, L is the short way through its bounds; for a destructible with
 * unbounded bounds such as a voxel world, the whole segment: keep such
 * segments short), and a perpendicular crossing's @thickness is the true
 * thickness whatever the resolution, because partly filled probes count
 * by their fraction. With a @radius the probes are cubes, not a
 * cylinder: matter within @radius of the line on any axis counts, and
 * @thickness is the matter averaged over the corridor's square section
 * (an estimate; measure thickness with @radius 0).
 *
 * An implementation without the occupancy virtual method is its bounds
 * box and is answered exactly, without marching: @hit_t is where the
 * segment enters the box grown by @radius, @thickness the length of the
 * centre line inside the box, or the box's thinnest side when only the
 * corridor's width touches it. A destroyed destructible of that kind
 * blocks nothing.
 *
 * Uses only +, -, *, /, sqrt and ceil: the same result on every machine.
 *
 * Returns: %TRUE when matter lies in the corridor
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destructible_segment_matter (LrgDestructible *self,
                                 const gdouble   *from,
                                 const gdouble   *to,
                                 gdouble          radius,
                                 gdouble         *hit_t,
                                 gdouble         *thickness);

/**
 * lrg_destructible_segment_blocked:
 * @self: an #LrgDestructible
 * @from: (array fixed-size=3): the start of the segment
 * @to: (array fixed-size=3): its end
 * @radius: half the width of the corridor (0 = a line of sight); >= 0
 * @hit_t: (out) (optional): where the first matter is met, 0 .. 1
 *
 * Whether this destructible's matter is in the way of a segment: a line
 * of sight, a shot, or (with a @radius) a body walking. The same march
 * as lrg_destructible_segment_matter(), stopped at the first blocked
 * probe; see there for the step rule and what a destructible without
 * the occupancy virtual method does.
 *
 * Returns: %TRUE when blocked
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destructible_segment_blocked (LrgDestructible *self,
                                  const gdouble   *from,
                                  const gdouble   *to,
                                  gdouble          radius,
                                  gdouble         *hit_t);

G_END_DECLS
