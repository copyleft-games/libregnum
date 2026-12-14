/* lrg-damage-event.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDamageEvent: one piece of damage (a blow, a blast, a shot, a load, a
 * cut) as plain data. The same event is fed to every destructible it
 * reaches, logged for replays and sent over the network as a fixed
 * 128-byte record. LrgDamageResult: what one destructible did with it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"

G_BEGIN_DECLS

/**
 * LRG_DAMAGE_EVENT_BYTES:
 *
 * Size of the byte form of an #LrgDamageEvent
 * (lrg_damage_event_to_bytes()).
 *
 * Since: 0.16
 */
#define LRG_DAMAGE_EVENT_BYTES (128)

/**
 * LrgDamageEvent:
 * @kind: the event's geometry and the unit of its magnitudes
 * @type: what did the damage (scaled per material)
 * @falloff: how the energy falls off inside @radius
 * @position: world position: the hit point, blast centre, muzzle, load
 *   centre or a point on the cut plane
 * @direction: unit direction: the blow or shot direction, the load
 *   direction (usually down) or the cut plane's normal; may be zero for
 *   an explosion
 * @radius: reach in m (blow and blast radius, projectile radius, load
 *   radius, cut disc radius); > 0
 * @length: for a projectile, the farthest distance it can travel in m;
 *   0 for other kinds
 * @energy: damage energy in J at the centre (0 for a pure load)
 * @impulse: momentum in N·s handed to loose pieces near the centre
 * @force: static force in N (a crush load the stress solver carries)
 * @instigator: who caused it (a player or entity id; 0 = unknown)
 * @seed: a per-event random seed: runtime fractures and effect
 *   jitter derive their randomness from it, so the same event always
 *   breaks things the same way
 * @tick: the simulation tick it was applied at (set by
 *   #LrgDestructionWorld)
 *
 * One damage event, a plain boxed struct. Build one with
 * lrg_damage_event_new_impact() and friends, then hand it to
 * lrg_destruction_world_apply_damage().
 *
 * Since: 0.16
 */
typedef struct
{
	LrgDamageKind    kind;
	LrgDamageType    type;
	LrgDamageFalloff falloff;
	gdouble          position[3];
	gdouble          direction[3];
	gdouble          radius;
	gdouble          length;
	gdouble          energy;
	gdouble          impulse;
	gdouble          force;
	guint64          instigator;
	guint64          seed;
	guint64          tick;
} LrgDamageEvent;

#define LRG_TYPE_DAMAGE_EVENT (lrg_damage_event_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_damage_event_get_type (void) G_GNUC_CONST;

/**
 * lrg_damage_event_new:
 * @kind: the kind
 * @type: the damage type
 *
 * Creates an event with @kind and @type at the origin, direction -Y,
 * radius 1 m, linear falloff and every magnitude 0.
 *
 * Returns: (transfer full): a new event; free with lrg_damage_event_free()
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new (LrgDamageKind kind,
                      LrgDamageType type);

/**
 * lrg_damage_event_new_impact:
 * @position: (array fixed-size=3): the hit point
 * @direction: (array fixed-size=3): the direction of the blow
 * @impulse: the momentum of the blow in N·s (> 0)
 * @speed: the closing speed in m/s (> 0)
 * @radius: how far the blow reaches in m (> 0)
 *
 * A blunt blow. Its energy is the kinetic energy ½·impulse·speed; the
 * falloff is quadratic.
 *
 * Returns: (transfer full) (nullable): the event, or %NULL for invalid
 *   arguments
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_impact (const gdouble *position,
                             const gdouble *direction,
                             gdouble        impulse,
                             gdouble        speed,
                             gdouble        radius);

/**
 * lrg_damage_event_new_explosion:
 * @position: (array fixed-size=3): the blast centre
 * @radius: the blast radius in m (> 0)
 * @energy: the energy in J at the centre (> 0)
 *
 * A blast with inverse-square falloff. It pushes loose pieces with an
 * impulse of sqrt(2·energy·1 kg) N·s at the centre (the momentum a 1 kg
 * piece gets from that energy).
 *
 * Returns: (transfer full) (nullable): the event, or %NULL for invalid
 *   arguments
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_explosion (const gdouble *position,
                                gdouble        radius,
                                gdouble        energy);

/**
 * lrg_damage_event_new_projectile:
 * @origin: (array fixed-size=3): where the projectile starts
 * @direction: (array fixed-size=3): its flight direction (normalised)
 * @mass: its mass in kg (> 0)
 * @speed: its speed in m/s (> 0)
 * @radius: its radius in m (> 0)
 * @range: the farthest it flies in m (> 0)
 *
 * A piercing shot. Energy ½·mass·speed², impulse mass·speed, constant
 * falloff along the flight line.
 *
 * Returns: (transfer full) (nullable): the event, or %NULL for invalid
 *   arguments
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_projectile (const gdouble *origin,
                                 const gdouble *direction,
                                 gdouble        mass,
                                 gdouble        speed,
                                 gdouble        radius,
                                 gdouble        range);

/**
 * lrg_damage_event_new_crush:
 * @position: (array fixed-size=3): the centre of the load
 * @direction: (array fixed-size=3): the direction it pushes (normalised)
 * @force: the force in N (> 0)
 * @radius: the radius of the loaded area in m (> 0)
 *
 * A static load (a parked vehicle, a heavy object resting on a floor).
 * It carries no energy: structures react through their stress solver.
 *
 * Returns: (transfer full) (nullable): the event, or %NULL for invalid
 *   arguments
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_crush (const gdouble *position,
                            const gdouble *direction,
                            gdouble        force,
                            gdouble        radius);

/**
 * lrg_damage_event_new_slice:
 * @position: (array fixed-size=3): a point on the cut plane
 * @normal: (array fixed-size=3): the plane's normal (normalised)
 * @radius: the radius of the cut disc in m (> 0)
 * @energy: the cutting energy in J (> 0)
 *
 * A cut along a plane, limited to a disc round @position.
 *
 * Returns: (transfer full) (nullable): the event, or %NULL for invalid
 *   arguments
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_slice (const gdouble *position,
                            const gdouble *normal,
                            gdouble        radius,
                            gdouble        energy);

/**
 * lrg_damage_event_copy:
 * @self: an event
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_copy (const LrgDamageEvent *self);

/**
 * lrg_damage_event_free:
 * @self: (nullable): an event
 *
 * Frees an event.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_damage_event_free (LrgDamageEvent *self);

/**
 * lrg_damage_event_equal:
 * @a: an event
 * @b: an event
 *
 * Returns: %TRUE when every field is bit-for-bit equal
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_damage_event_equal (const LrgDamageEvent *a,
                        const LrgDamageEvent *b);

/**
 * lrg_damage_event_validate:
 * @self: an event
 * @error: (nullable): return location for a #GError
 *
 * Checks that every field is in range: known enums, finite numbers, a
 * radius > 0, magnitudes >= 0, a unit (or, for an explosion, zero)
 * direction, a length > 0 for a projectile and 0 otherwise.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT naming the field
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_damage_event_validate (const LrgDamageEvent  *self,
                           GError               **error);

/**
 * lrg_damage_event_falloff_at:
 * @self: an event
 * @distance: a distance in m from the event's centre line or point
 *
 * The falloff factor (0 .. 1) at @distance inside the radius.
 *
 * Returns: the factor; 0 at or past the radius
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_damage_event_falloff_at (const LrgDamageEvent *self,
                             gdouble               distance);

/**
 * lrg_damage_event_distance_to:
 * @self: an event
 * @point: (array fixed-size=3): a world point
 *
 * The distance the falloff is measured over: from the position (impact,
 * explosion, crush), from the flight segment (projectile), or, for a
 * slice, the larger of the in-plane distance and twenty times the
 * distance to the plane (so the cut stays thin).
 *
 * Returns: the distance in m
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_damage_event_distance_to (const LrgDamageEvent *self,
                              const gdouble        *point);

/**
 * lrg_damage_event_energy_at:
 * @self: an event
 * @point: (array fixed-size=3): a world point
 *
 * Returns: the energy in J that reaches @point (energy times the
 *   falloff at lrg_damage_event_distance_to())
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_damage_event_energy_at (const LrgDamageEvent *self,
                            const gdouble        *point);

/**
 * lrg_damage_event_impulse_at:
 * @self: an event
 * @point: (array fixed-size=3): a world point
 * @out: (out caller-allocates) (array fixed-size=3): the impulse vector
 *   in N·s a loose piece at @point receives
 *
 * The push a loose piece gets: away from the centre for an explosion,
 * along the direction otherwise, scaled by the falloff.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_damage_event_impulse_at (const LrgDamageEvent *self,
                             const gdouble        *point,
                             gdouble              *out);

/**
 * lrg_damage_event_get_bounds:
 * @self: an event
 * @min: (out caller-allocates) (array fixed-size=3): box minimum
 * @max: (out caller-allocates) (array fixed-size=3): box maximum
 *
 * The world box everything the event can reach lies in.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_damage_event_get_bounds (const LrgDamageEvent *self,
                             gdouble              *min,
                             gdouble              *max);

/**
 * lrg_damage_event_derive_seed:
 * @self: an event
 * @salt: a value identifying who asks (a destructible id hash, a chunk
 *   index)
 *
 * A seed for randomness tied to this event and @salt: the same event
 * and salt always give the same seed, on every machine.
 *
 * Returns: a 64-bit seed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_damage_event_derive_seed (const LrgDamageEvent *self,
                              guint64               salt);

/**
 * lrg_damage_event_to_bytes:
 * @self: an event
 *
 * The %LRG_DAMAGE_EVENT_BYTES-byte record: magic `LRDE`, format version,
 * the enums, every number little-endian and a 64-bit checksum. The
 * layout is documented in `docs/modules/destruction/damage-event.org`.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_damage_event_to_bytes (const LrgDamageEvent *self);

/**
 * lrg_damage_event_new_from_bytes:
 * @bytes: a record made by lrg_damage_event_to_bytes()
 * @error: (nullable): return location for a #GError
 *
 * Reads and validates a record.
 *
 * Returns: (transfer full) (nullable): the event, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_CORRUPT (wrong size, magic or checksum),
 *   %LRG_DESTRUCTION_ERROR_VERSION or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (a field out of range)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageEvent *
lrg_damage_event_new_from_bytes (GBytes  *bytes,
                                 GError **error);

/**
 * LrgDamageResult:
 * @state_before: the destructible's state before the event
 * @state_after: its state after the event
 * @energy_absorbed: effective damage in J the destructible took (after
 *   material multipliers and hardness)
 * @pieces_damaged: pieces (chunks, tiles, voxels, pixels) that lost
 *   health but held
 * @pieces_broken: pieces whose health ran out
 * @pieces_detached: pieces that came loose and became debris
 * @volume_removed: volume in m³ (area in m² in 2D) that left the
 *   standing structure
 * @hit: %TRUE when @hit_point and @hit_normal are set
 * @hit_point: where the event met the destructible's surface
 * @hit_normal: the surface normal there
 *
 * What a destructible did with one event. A plain boxed struct.
 *
 * Since: 0.16
 */
typedef struct
{
	LrgDestructibleState state_before;
	LrgDestructibleState state_after;
	gdouble              energy_absorbed;
	guint                pieces_damaged;
	guint                pieces_broken;
	guint                pieces_detached;
	gdouble              volume_removed;
	gboolean             hit;
	gdouble              hit_point[3];
	gdouble              hit_normal[3];
} LrgDamageResult;

#define LRG_TYPE_DAMAGE_RESULT (lrg_damage_result_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_damage_result_get_type (void) G_GNUC_CONST;

/**
 * lrg_damage_result_copy:
 * @self: a result
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDamageResult *
lrg_damage_result_copy (const LrgDamageResult *self);

/**
 * lrg_damage_result_free:
 * @self: (nullable): a result
 *
 * Frees a result.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_damage_result_free (LrgDamageResult *self);

/**
 * lrg_damage_result_init:
 * @self: (out caller-allocates): a result to reset
 * @state: the destructible's current state
 *
 * Zeroes @self and sets both states to @state. Destructibles call this
 * before filling a result.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_damage_result_init (LrgDamageResult      *self,
                        LrgDestructibleState  state);

/**
 * lrg_damage_result_changed:
 * @self: a result
 *
 * Returns: %TRUE when the event did anything: absorbed energy, damaged
 *   or removed pieces, or changed the state
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_damage_result_changed (const LrgDamageResult *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgDamageEvent, lrg_damage_event_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgDamageResult, lrg_damage_result_free)

G_END_DECLS
