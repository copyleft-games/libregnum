/* lrg-weapon-damage.h - What one shot does to the environment
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgWeaponDamage describes the damage one pull of a trigger does to
 * destructibles: a bullet, a load of shot, a rocket, a grenade, a blow.
 * It turns a muzzle position and an aim direction into LrgDamageEvents
 * and queues them on an LrgDestructionWorld. The shooter templates
 * (LrgFPSTemplate, LrgThirdPersonTemplate, LrgShooter2DTemplate) carry
 * one and use it when they fire.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destruction-types.h"
#include "../destruction/lrg-damage-event.h"
#include "../destruction/lrg-destruction-world.h"

G_BEGIN_DECLS

/**
 * LRG_WEAPON_DAMAGE_MAX_PELLETS:
 *
 * Most pellets (damage events) one shot makes.
 *
 * Since: 0.17
 */
#define LRG_WEAPON_DAMAGE_MAX_PELLETS (64u)

/**
 * LrgWeaponDamage:
 * @kind: the geometry of the damage: %LRG_DAMAGE_KIND_PROJECTILE (a
 *   bullet along the aim line), %LRG_DAMAGE_KIND_EXPLOSION (a blast
 *   where the shot lands) or %LRG_DAMAGE_KIND_IMPACT (a blow where it
 *   lands)
 * @type: what does the damage (materials scale each type)
 * @falloff: how the energy falls off inside @radius
 * @energy: energy of one pellet in J (the muzzle energy of a bullet,
 *   the energy of a warhead, the kinetic energy of a blow)
 * @impulse: momentum of one pellet in N·s, handed to loose pieces
 * @radius: reach in m: how far from its flight line a projectile does
 *   damage, the blast radius, the reach of a blow
 * @range: how far the shot goes in m; a blast or blow that meets
 *   nothing happens at this distance (a blow: not at all)
 * @penetration: how far a projectile goes on in m after it first hits
 *   something (0 for the other kinds)
 * @pellets: damage events per shot, 1..%LRG_WEAPON_DAMAGE_MAX_PELLETS
 * @spread: half angle of the cone the pellets are spread in, in radians
 *   (0: every pellet along the aim line; at most 1.5)
 *
 * What one shot does to the environment: a plain boxed struct. Make one
 * with lrg_weapon_damage_new_preset() and change fields freely; real
 * muzzle energies do little to concrete, so games usually scale @energy.
 *
 * Since: 0.17
 */
typedef struct _LrgWeaponDamage LrgWeaponDamage;

struct _LrgWeaponDamage
{
	LrgDamageKind    kind;
	LrgDamageType    type;
	LrgDamageFalloff falloff;
	gdouble          energy;
	gdouble          impulse;
	gdouble          radius;
	gdouble          range;
	gdouble          penetration;
	guint            pellets;
	gdouble          spread;
};

#define LRG_TYPE_WEAPON_DAMAGE (lrg_weapon_damage_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_weapon_damage_get_type (void) G_GNUC_CONST;

/**
 * lrg_weapon_damage_new:
 *
 * Returns: (transfer full): the "rifle" preset; free with
 *   lrg_weapon_damage_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgWeaponDamage * lrg_weapon_damage_new (void);

/**
 * lrg_weapon_damage_new_preset:
 * @preset: a name from lrg_weapon_damage_list_presets()
 * @error: (nullable): return location for an error
 *
 * The presets, with real energies:
 *
 * - `pistol`: 9 x 19 mm, 8 g at 360 m/s: 518 J, 2.9 N·s, 50 m;
 * - `rifle`: 7.62 x 51 mm NATO, 9.5 g at 833 m/s: 3300 J, 7.9 N·s,
 *   800 m, goes 0.5 m into what it hits;
 * - `shotgun`: 12 gauge 00 buckshot, 9 pellets of 3.5 g at 400 m/s:
 *   280 J and 1.4 N·s each, 40 m, a 2.5 degree cone;
 * - `rocket`: a shaped-charge rocket with a warhead worth 1 kg of TNT:
 *   4.2 MJ, 3 m blast, 300 m;
 * - `grenade`: a hand grenade with 180 g of Composition B (0.24 kg of
 *   TNT): 1.0 MJ, 2.5 m blast, thrown 30 m;
 * - `melee`: a 4.5 kg sledgehammer at 9 m/s: 180 J, 40 N·s, 0.4 m
 *   round the hit, 2 m reach.
 *
 * Returns: (transfer full) (nullable): the preset, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_NOT_FOUND
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgWeaponDamage * lrg_weapon_damage_new_preset (const gchar  *preset,
                                                GError      **error);

/**
 * lrg_weapon_damage_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the preset names
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_weapon_damage_list_presets (void);

/**
 * lrg_weapon_damage_copy:
 * @self: a weapon damage
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgWeaponDamage * lrg_weapon_damage_copy (const LrgWeaponDamage *self);

/**
 * lrg_weapon_damage_free:
 * @self: (nullable): a weapon damage
 *
 * Frees a weapon damage.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_weapon_damage_free (LrgWeaponDamage *self);

/**
 * lrg_weapon_damage_equal:
 * @a: a weapon damage
 * @b: a weapon damage
 *
 * Returns: %TRUE when every field is equal
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weapon_damage_equal (const LrgWeaponDamage *a,
                                  const LrgWeaponDamage *b);

/**
 * lrg_weapon_damage_validate:
 * @self: a weapon damage
 * @error: (nullable): return location for an error
 *
 * Checks every field: a projectile, explosion or impact kind, known
 * enums, finite numbers, @radius and @range above 0, magnitudes of at
 * least 0, 1 to %LRG_WEAPON_DAMAGE_MAX_PELLETS pellets, a spread of 0 to
 * 1.5 rad.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT naming the field
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weapon_damage_validate (const LrgWeaponDamage  *self,
                                     GError                **error);

/**
 * lrg_weapon_damage_get_pellet_direction:
 * @self: a weapon damage
 * @direction: (array fixed-size=3): the aim direction (any length above
 *   0)
 * @seed: the shot's seed
 * @pellet: the pellet index, below @self's pellet count
 * @out: (out caller-allocates) (array fixed-size=3): the unit direction
 *   of that pellet
 *
 * The direction of one pellet: the aim direction tilted by a point
 * drawn uniformly from the spread cone's disc. The draw comes from an
 * #LrgRandomStream of (@seed, @pellet) and uses no C library
 * trigonometry, so the same arguments give the same bits on every
 * machine. With a spread of 0 it is the normalised aim direction.
 *
 * Returns: %FALSE (and @out zeroed) for a zero or non-finite direction
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weapon_damage_get_pellet_direction (const LrgWeaponDamage *self,
                                                 const gdouble         *direction,
                                                 guint64                seed,
                                                 guint                  pellet,
                                                 gdouble               *out);

/**
 * lrg_weapon_damage_make_events:
 * @self: a weapon damage
 * @origin: (array fixed-size=3): the muzzle for a projectile; the point
 *   of the blast or blow for the other kinds
 * @direction: (array fixed-size=3): the aim direction
 * @seed: the shot's seed (pellet spread; each event's own seed derives
 *   from it)
 * @instigator: who fired (0: unknown)
 *
 * The shot's damage events without looking at any world: one per
 * pellet. A projectile's event starts at @origin and reaches the whole
 * range along its pellet direction; an explosion or impact event is
 * centred on @origin. Use lrg_weapon_damage_fire() to find where a shot
 * lands and queue the events.
 *
 * Returns: (transfer full) (element-type LrgDamageEvent) (nullable): the
 *   events, pellet 0 first; %NULL for an invalid weapon or direction
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_weapon_damage_make_events (const LrgWeaponDamage *self,
                                           const gdouble         *origin,
                                           const gdouble         *direction,
                                           guint64                seed,
                                           guint64                instigator);

/**
 * lrg_weapon_damage_trace:
 * @world: a destruction world
 * @origin: (array fixed-size=3): where the ray starts, in world units
 * @direction: (array fixed-size=3): its unit direction
 * @max_distance: how far to look, in world units (> 0)
 * @distance: (out) (optional): the distance to the first thing hit
 *
 * Finds what a shot meets first. With a dynamics world
 * (lrg_destruction_world_set_dynamics()) that is its nearest body along
 * the ray (the ground and debris included). Without one the
 * destructibles are asked in registration order: an
 * #LrgDestructibleMesh by the boxes of its standing and falling chunks,
 * an #LrgDestructibleTilemap by its solid tiles (in the XY plane), any
 * other by its bounds (ignored while the ray starts inside them).
 *
 * Returns: %TRUE when something is hit within @max_distance
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weapon_damage_trace (LrgDestructionWorld *world,
                                  const gdouble       *origin,
                                  const gdouble       *direction,
                                  gdouble              max_distance,
                                  gdouble             *distance);

/**
 * lrg_weapon_damage_fire:
 * @self: a weapon damage
 * @world: the destruction world to damage
 * @origin: (array fixed-size=3): the muzzle, in world units
 * @direction: (array fixed-size=3): the aim direction
 * @units_per_meter: world units per metre (1 in a 3D world in metres;
 *   the same value as the 2D destructibles' `units-per-meter`)
 * @seed: the shot's seed
 * @instigator: who fired (0: unknown)
 * @error: (nullable): return location for an error
 *
 * Fires one shot: every pellet is traced (lrg_weapon_damage_trace())
 * and its damage event queued on @world
 * (lrg_destruction_world_queue_damage(): applied at the world's next
 * step, safe from anywhere).
 *
 * - A projectile's event starts one radius before what it hits and goes
 *   on for the penetration depth; when it hits nothing it covers the
 *   whole range from the muzzle.
 * - An explosion happens where the pellet hits, or at the end of the
 *   range.
 * - A blow lands where the pellet hits; when it hits nothing within the
 *   range there is no event.
 *
 * Positions, the radius and the range are multiplied by
 * @units_per_meter in the events (energies and impulses stay in J and
 * N·s), as the 2D destructibles expect.
 *
 * Returns: (transfer full) (element-type LrgDamageEvent) (nullable): the
 *   events queued (possibly none), or %NULL with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an invalid weapon,
 *   direction or scale
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
GPtrArray * lrg_weapon_damage_fire (const LrgWeaponDamage  *self,
                                    LrgDestructionWorld    *world,
                                    const gdouble          *origin,
                                    const gdouble          *direction,
                                    gdouble                 units_per_meter,
                                    guint64                 seed,
                                    guint64                 instigator,
                                    GError                **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgWeaponDamage, lrg_weapon_damage_free)

G_END_DECLS
