/* lrg-destruction-types.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Shared constants, enumerations and the error domain of the destruction
 * module (materials, damage events, destructibles, the destruction world,
 * debris and effects).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/**
 * LRG_DESTRUCTION_FORMAT_VERSION:
 *
 * Version of the serialized forms of the destruction module: the
 * `.rdmat` material document and the #LrgDamageEvent byte form. Readers
 * refuse other versions with %LRG_DESTRUCTION_ERROR_VERSION.
 *
 * Since: 0.16
 */
#define LRG_DESTRUCTION_FORMAT_VERSION (1)

/**
 * LRG_DAMAGE_TYPE_COUNT:
 *
 * Number of #LrgDamageType values (the length of a material's damage
 * multiplier table).
 *
 * Since: 0.16
 */
#define LRG_DAMAGE_TYPE_COUNT (7)

/**
 * LRG_DESTRUCTION_ERROR:
 *
 * Error domain of the destruction module. Errors are #LrgDestructionError
 * codes.
 *
 * Since: 0.16
 */
#define LRG_DESTRUCTION_ERROR (lrg_destruction_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_destruction_error_quark (void);

/**
 * LrgDestructionError:
 * @LRG_DESTRUCTION_ERROR_FAILED: generic failure
 * @LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT: an argument is out of range or
 *   not finite
 * @LRG_DESTRUCTION_ERROR_PARSE: a text document (`.rdmat` YAML) is
 *   malformed, has an unknown key or a value out of range
 * @LRG_DESTRUCTION_ERROR_CORRUPT: serialized binary data is truncated or
 *   inconsistent (bad magic, bad checksum, impossible counts)
 * @LRG_DESTRUCTION_ERROR_VERSION: serialized data has an unsupported
 *   format version
 * @LRG_DESTRUCTION_ERROR_IO: a file could not be read or written
 * @LRG_DESTRUCTION_ERROR_NOT_FOUND: a named preset, destructible or debris
 *   piece does not exist
 * @LRG_DESTRUCTION_ERROR_DUPLICATE: an id is already registered
 *
 * Error codes of %LRG_DESTRUCTION_ERROR.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTION_ERROR_FAILED,
	LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT,
	LRG_DESTRUCTION_ERROR_PARSE,
	LRG_DESTRUCTION_ERROR_CORRUPT,
	LRG_DESTRUCTION_ERROR_VERSION,
	LRG_DESTRUCTION_ERROR_IO,
	LRG_DESTRUCTION_ERROR_NOT_FOUND,
	LRG_DESTRUCTION_ERROR_DUPLICATE
} LrgDestructionError;

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTION_ERROR (lrg_destruction_error_get_type ())

/**
 * LrgDamageKind:
 * @LRG_DAMAGE_KIND_IMPACT: a blow at a point (a hammer, a collision); the
 *   magnitude is an impulse in N·s, felt within the radius
 * @LRG_DAMAGE_KIND_EXPLOSION: a spherical blast; the magnitude is energy
 *   in J, falling off to zero at the radius
 * @LRG_DAMAGE_KIND_PROJECTILE: a fast body travelling along the direction
 *   from the position (a bullet, a cannonball); the magnitude is kinetic
 *   energy in J, the radius is the projectile's radius and it penetrates
 *   until its energy is spent
 * @LRG_DAMAGE_KIND_CRUSH: a slow, heavy load on an area (a falling
 *   slab, a vehicle on a floor); the magnitude is a force in N
 * @LRG_DAMAGE_KIND_SLICE: a cut by a plane through the position whose
 *   normal is the direction, limited to a disc of the radius; the
 *   magnitude is energy in J
 *
 * The geometry of a #LrgDamageEvent and the unit of its magnitude.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DAMAGE_KIND_IMPACT,
	LRG_DAMAGE_KIND_EXPLOSION,
	LRG_DAMAGE_KIND_PROJECTILE,
	LRG_DAMAGE_KIND_CRUSH,
	LRG_DAMAGE_KIND_SLICE
} LrgDamageKind;

LRG_AVAILABLE_IN_ALL
GType lrg_damage_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DAMAGE_KIND (lrg_damage_kind_get_type ())

/**
 * LrgDamageType:
 * @LRG_DAMAGE_TYPE_BLUNT: blows and collisions
 * @LRG_DAMAGE_TYPE_PIERCE: bullets, arrows, spikes
 * @LRG_DAMAGE_TYPE_BLAST: explosions and shock waves
 * @LRG_DAMAGE_TYPE_CUT: blades, saws, lasers
 * @LRG_DAMAGE_TYPE_THERMAL: fire, heat and frost
 * @LRG_DAMAGE_TYPE_CRUSH: slow heavy loads
 * @LRG_DAMAGE_TYPE_ELECTRIC: current through a thing. Since 0.42
 *
 * What did the damage. Every #LrgDestructionMaterial scales each type by
 * its own multiplier (glass shrugs off heat but not blows; metal resists
 * blows but bends).
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DAMAGE_TYPE_BLUNT,
	LRG_DAMAGE_TYPE_PIERCE,
	LRG_DAMAGE_TYPE_BLAST,
	LRG_DAMAGE_TYPE_CUT,
	LRG_DAMAGE_TYPE_THERMAL,
	LRG_DAMAGE_TYPE_CRUSH,
	LRG_DAMAGE_TYPE_ELECTRIC
} LrgDamageType;

LRG_AVAILABLE_IN_ALL
GType lrg_damage_type_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DAMAGE_TYPE (lrg_damage_type_get_type ())

/**
 * LrgDamageFalloff:
 * @LRG_DAMAGE_FALLOFF_CONSTANT: the full magnitude everywhere inside the
 *   radius
 * @LRG_DAMAGE_FALLOFF_LINEAR: 1 - d / r
 * @LRG_DAMAGE_FALLOFF_QUADRATIC: the square of 1 - d / r
 * @LRG_DAMAGE_FALLOFF_INVERSE_SQUARE: 1 / (1 + (4 d / r)²), cut to zero at
 *   the radius (a physical blast: sharp at the centre, long tail)
 *
 * How an event's magnitude falls off with distance d from its position
 * inside its radius r. Outside the radius the magnitude is 0.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DAMAGE_FALLOFF_CONSTANT,
	LRG_DAMAGE_FALLOFF_LINEAR,
	LRG_DAMAGE_FALLOFF_QUADRATIC,
	LRG_DAMAGE_FALLOFF_INVERSE_SQUARE
} LrgDamageFalloff;

LRG_AVAILABLE_IN_ALL
GType lrg_damage_falloff_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DAMAGE_FALLOFF (lrg_damage_falloff_get_type ())

/**
 * LrgDestructionDimension:
 * @LRG_DESTRUCTION_DIMENSION_2D: a 2D target (pixel terrain, tilemap,
 *   sprite); events are tested in the XY plane and Z is ignored
 * @LRG_DESTRUCTION_DIMENSION_3D: a 3D target (mesh, structure, terrain,
 *   voxel world)
 *
 * Which space a destructible lives in.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTION_DIMENSION_2D,
	LRG_DESTRUCTION_DIMENSION_3D
} LrgDestructionDimension;

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_dimension_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTION_DIMENSION (lrg_destruction_dimension_get_type ())

/**
 * LrgDestructibleState:
 * @LRG_DESTRUCTIBLE_STATE_INTACT: untouched (or fully restored)
 * @LRG_DESTRUCTIBLE_STATE_DAMAGED: took damage (cracks, dents, lost
 *   health) but nothing came off
 * @LRG_DESTRUCTIBLE_STATE_BROKEN: pieces came off; part of it still stands
 * @LRG_DESTRUCTIBLE_STATE_DESTROYED: nothing of it stands
 *
 * Coarse life cycle of a destructible. States only move forward, except
 * through lrg_destructible_restore() or a state load.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTIBLE_STATE_INTACT,
	LRG_DESTRUCTIBLE_STATE_DAMAGED,
	LRG_DESTRUCTIBLE_STATE_BROKEN,
	LRG_DESTRUCTIBLE_STATE_DESTROYED
} LrgDestructibleState;

LRG_AVAILABLE_IN_ALL
GType lrg_destructible_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTIBLE_STATE (lrg_destructible_state_get_type ())

/**
 * LrgDestructionChunkState:
 * @LRG_DESTRUCTION_CHUNK_ATTACHED: part of the standing structure
 * @LRG_DESTRUCTION_CHUNK_FALLING: broke off: a dynamic body (alone or in
 *   a falling cluster of chunks)
 * @LRG_DESTRUCTION_CHUNK_GONE: destroyed (turned to dust, or shattered
 *   into smaller pieces), or its body was removed as debris
 *
 * What became of one piece of a fractured destructible.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTION_CHUNK_ATTACHED,
	LRG_DESTRUCTION_CHUNK_FALLING,
	LRG_DESTRUCTION_CHUNK_GONE
} LrgDestructionChunkState;

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_chunk_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTION_CHUNK_STATE (lrg_destruction_chunk_state_get_type ())

/**
 * LrgDestructionEffectKind:
 * @LRG_DESTRUCTION_EFFECT_DUST: a puff of dust where a surface was hit or
 *   a piece broke off
 * @LRG_DESTRUCTION_EFFECT_SHARDS: small fragments (splinters, glass,
 *   sparks) thrown from the hit
 * @LRG_DESTRUCTION_EFFECT_CRACK: a crack mark left on a surface
 * @LRG_DESTRUCTION_EFFECT_SCORCH: a burn mark left by a blast or heat
 * @LRG_DESTRUCTION_EFFECT_SOUND: a sound (impact, crack, break, crumble)
 * @LRG_DESTRUCTION_EFFECT_SHAKE: camera shake from a blast or a collapse
 *
 * The kinds of feedback #LrgDestructionEffects produces.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTION_EFFECT_DUST,
	LRG_DESTRUCTION_EFFECT_SHARDS,
	LRG_DESTRUCTION_EFFECT_CRACK,
	LRG_DESTRUCTION_EFFECT_SCORCH,
	LRG_DESTRUCTION_EFFECT_SOUND,
	LRG_DESTRUCTION_EFFECT_SHAKE
} LrgDestructionEffectKind;

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_effect_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTION_EFFECT_KIND (lrg_destruction_effect_kind_get_type ())

/**
 * LrgDestructionSound:
 * @LRG_DESTRUCTION_SOUND_NONE: silent
 * @LRG_DESTRUCTION_SOUND_STONE: stone, concrete, brick and plaster
 *   (a dull knock, a crumble when breaking)
 * @LRG_DESTRUCTION_SOUND_WOOD: wood (a hollow knock, a splintering crack)
 * @LRG_DESTRUCTION_SOUND_GLASS: glass and ice (a ring, a shatter)
 * @LRG_DESTRUCTION_SOUND_METAL: metal (a clang, a groan when bending)
 * @LRG_DESTRUCTION_SOUND_DIRT: soil and sand (a thud, a slide)
 *
 * Which family of sounds a material makes when hit and when it breaks.
 *
 * Since: 0.16
 */
typedef enum
{
	LRG_DESTRUCTION_SOUND_NONE,
	LRG_DESTRUCTION_SOUND_STONE,
	LRG_DESTRUCTION_SOUND_WOOD,
	LRG_DESTRUCTION_SOUND_GLASS,
	LRG_DESTRUCTION_SOUND_METAL,
	LRG_DESTRUCTION_SOUND_DIRT
} LrgDestructionSound;

LRG_AVAILABLE_IN_ALL
GType lrg_destruction_sound_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_DESTRUCTION_SOUND (lrg_destruction_sound_get_type ())

G_END_DECLS
