/* lrg-destruction-material.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructionMaterial: what a destructible is made of. Strength
 * (bond limits for the stress solver, toughness for health, hardness for
 * ignoring small hits), how it breaks (fracture pattern, chunk size,
 * hierarchy depth, grain), whether it bends (yield, max dent), what its
 * debris does (lifetime, smallest piece) and how it looks and sounds
 * (dust and debris colours, sound family, cracks). Loaded from and saved
 * to `.rdmat` YAML; nine built-in presets.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "../physics/lrg-fracture.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTION_MATERIAL (lrg_destruction_material_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructionMaterial, lrg_destruction_material, LRG, DESTRUCTION_MATERIAL, GObject)

/**
 * lrg_destruction_material_new:
 * @name: the material's name (any non-empty UTF-8 text)
 *
 * Creates a material with the defaults of generic stone: density
 * 2400 kg/m³, tensile 2 MPa, compressive 30 MPa, shear 4 MPa,
 * toughness 200 kJ/m³, hardness 50 J, Voronoi pattern, 0.25 m chunks,
 * no hierarchy, not deformable, every damage multiplier 1.
 *
 * Returns: (transfer full): a new #LrgDestructionMaterial
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destruction_material_new (const gchar *name);

/**
 * lrg_destruction_material_new_preset:
 * @preset: a preset name from lrg_destruction_material_list_presets()
 * @error: (nullable): return location for a #GError
 *
 * Creates a material from a built-in preset. The presets are
 * `concrete`, `brick`, `stone`, `wood`, `glass`, `metal`, `ice`, `dirt`
 * and `plaster`; their values are documented in
 * `docs/modules/destruction/material.org`.
 *
 * Returns: (transfer full) (nullable): a new material named @preset, or
 *   %NULL with %LRG_DESTRUCTION_ERROR_NOT_FOUND
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destruction_material_new_preset (const gchar  *preset,
                                     GError      **error);

/**
 * lrg_destruction_material_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the built-in preset
 *   names, in a fixed order
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar * const *
lrg_destruction_material_list_presets (void);

/**
 * lrg_destruction_material_new_from_file:
 * @path: a `.rdmat` file
 * @error: (nullable): return location for a #GError
 *
 * Loads a material from a `.rdmat` document.
 *
 * Returns: (transfer full) (nullable): the material, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_IO, %LRG_DESTRUCTION_ERROR_PARSE or
 *   %LRG_DESTRUCTION_ERROR_VERSION
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destruction_material_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_destruction_material_new_from_data:
 * @data: (array length=length) (element-type guint8): `.rdmat` YAML text
 * @length: length of @data in bytes, or -1 when NUL-terminated
 * @error: (nullable): return location for a #GError
 *
 * Parses a material from `.rdmat` text. Unknown keys, values out of
 * range, a missing `name` and a `version` other than
 * %LRG_DESTRUCTION_FORMAT_VERSION are errors. A `preset` key starts
 * from that preset before the other keys apply.
 *
 * Returns: (transfer full) (nullable): the material, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_PARSE, %LRG_DESTRUCTION_ERROR_VERSION or
 *   %LRG_DESTRUCTION_ERROR_NOT_FOUND (unknown preset)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destruction_material_new_from_data (const gchar  *data,
                                        gssize        length,
                                        GError      **error);

/**
 * lrg_destruction_material_to_data:
 * @self: an #LrgDestructionMaterial
 *
 * Writes every field as `.rdmat` YAML. Numbers are written with
 * seventeen significant digits, so a save and a load give an equal
 * material (lrg_destruction_material_equal()).
 *
 * Returns: (transfer full): the document
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_destruction_material_to_data (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_save_to_file:
 * @self: an #LrgDestructionMaterial
 * @path: the file to write (replaced atomically)
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE on success, %FALSE with %LRG_DESTRUCTION_ERROR_IO
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_material_save_to_file (LrgDestructionMaterial  *self,
                                       const gchar             *path,
                                       GError                 **error);

/**
 * lrg_destruction_material_copy:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: (transfer full): an independent copy with every field equal
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial *
lrg_destruction_material_copy (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_equal:
 * @a: an #LrgDestructionMaterial
 * @b: an #LrgDestructionMaterial
 *
 * Returns: %TRUE when every field of @a and @b is equal
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_material_equal (LrgDestructionMaterial *a,
                                LrgDestructionMaterial *b);

/**
 * lrg_destruction_material_get_name:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: (transfer none): the name
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_destruction_material_get_name (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_density:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the density in kg/m³ (in 2D: kg/m², per metre of depth)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_density (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_tensile_strength:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the stress in Pa a bond survives when pulled apart
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_tensile_strength (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_compressive_strength:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the stress in Pa a bond survives when pushed together
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_compressive_strength (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_shear_strength:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the stress in Pa a bond survives sideways
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_shear_strength (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_toughness:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the energy in J/m³ (J/m² in 2D) it takes to break a volume
 *   of the material off: a piece's health is toughness times volume
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_toughness (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_hardness:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the energy in J one event must exceed (after the damage
 *   multiplier) before it does anything: hits below it leave no mark
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_hardness (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_blast_resistance:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: how much blast energy a metre of this material soaks up, as a
 *   fraction of the toughness (used by ray-propagated explosions in voxel
 *   and pixel worlds: a resistant wall shields what is behind it)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_blast_resistance (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_pattern:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the fracture pattern
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgFracturePattern
lrg_destruction_material_get_pattern (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_chunk_size:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the typical edge length in m of a first-level fracture chunk
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_chunk_size (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_hierarchy_depth:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: how many times a chunk may break again (0 .. 4)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_destruction_material_get_hierarchy_depth (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_grain_axis:
 * @self: an #LrgDestructionMaterial
 * @out: (out caller-allocates) (array fixed-size=3): the unit grain axis
 *   in the destructible's local frame
 *
 * The axis splinter chunks are stretched along and slices are cut
 * across.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_get_grain_axis (LrgDestructionMaterial *self,
                                         gdouble                *out);

/**
 * lrg_destruction_material_set_grain_axis:
 * @self: an #LrgDestructionMaterial
 * @axis: (array fixed-size=3): a non-zero direction (normalised)
 *
 * Sets the grain axis. A zero or non-finite axis is ignored.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_set_grain_axis (LrgDestructionMaterial *self,
                                         const gdouble          *axis);

/**
 * lrg_destruction_material_get_deformable:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: %TRUE when hits dent the material before they break it
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_material_get_deformable (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_yield_strength:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the stress in Pa past which a deformable material dents
 *   permanently
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_yield_strength (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_max_deformation:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the deepest dent in m before the material tears
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_max_deformation (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_damage_multiplier:
 * @self: an #LrgDestructionMaterial
 * @type: a damage type
 *
 * Returns: the factor events of @type are scaled by (0 = immune)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_damage_multiplier (LrgDestructionMaterial *self,
                                                LrgDamageType           type);

/**
 * lrg_destruction_material_set_damage_multiplier:
 * @self: an #LrgDestructionMaterial
 * @type: a damage type
 * @multiplier: a finite factor >= 0
 *
 * Sets the factor of one damage type. Invalid values are ignored.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_set_damage_multiplier (LrgDestructionMaterial *self,
                                                LrgDamageType           type,
                                                gdouble                 multiplier);

/**
 * lrg_destruction_material_effective_damage:
 * @self: an #LrgDestructionMaterial
 * @type: the damage type
 * @energy: raw event energy in J at the point
 *
 * The damage the material takes from @energy: energy times the type's
 * multiplier, minus the hardness, never below 0.
 *
 * Returns: the effective damage in J
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_effective_damage (LrgDestructionMaterial *self,
                                           LrgDamageType           type,
                                           gdouble                 energy);

/**
 * lrg_destruction_material_health_for_volume:
 * @self: an #LrgDestructionMaterial
 * @volume: a volume in m³ (area in m² for 2D)
 *
 * Returns: toughness times @volume: the damage in J that breaks a piece
 *   of that size
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_health_for_volume (LrgDestructionMaterial *self,
                                            gdouble                 volume);

/**
 * lrg_destruction_material_get_debris_color:
 * @self: an #LrgDestructionMaterial
 * @out: (out caller-allocates) (array fixed-size=4): RGBA bytes
 *
 * The colour of debris pieces and shards.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_get_debris_color (LrgDestructionMaterial *self,
                                           guint8                 *out);

/**
 * lrg_destruction_material_set_debris_color:
 * @self: an #LrgDestructionMaterial
 * @rgba: (array fixed-size=4): RGBA bytes
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_set_debris_color (LrgDestructionMaterial *self,
                                           const guint8           *rgba);

/**
 * lrg_destruction_material_get_dust_color:
 * @self: an #LrgDestructionMaterial
 * @out: (out caller-allocates) (array fixed-size=4): RGBA bytes
 *
 * The colour of dust puffs.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_get_dust_color (LrgDestructionMaterial *self,
                                         guint8                 *out);

/**
 * lrg_destruction_material_set_dust_color:
 * @self: an #LrgDestructionMaterial
 * @rgba: (array fixed-size=4): RGBA bytes
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void
lrg_destruction_material_set_dust_color (LrgDestructionMaterial *self,
                                         const guint8           *rgba);

/**
 * lrg_destruction_material_get_sound:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the sound family
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionSound
lrg_destruction_material_get_sound (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_debris_lifetime:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: seconds a debris piece lives before it fades (0 = until the
 *   debris budget needs the slot)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_debris_lifetime (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_min_debris_volume:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: pieces smaller than this (m³, m² in 2D) turn into dust
 *   particles instead of bodies
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_min_debris_volume (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_leaves_cracks:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: %TRUE when hits that do not break the material leave crack
 *   decals
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_destruction_material_get_leaves_cracks (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_friction:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the friction coefficient of debris bodies
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_friction (LrgDestructionMaterial *self);

/**
 * lrg_destruction_material_get_restitution:
 * @self: an #LrgDestructionMaterial
 *
 * Returns: the bounciness of debris bodies (0 .. 1)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_destruction_material_get_restitution (LrgDestructionMaterial *self);

G_END_DECLS
