/* lrg-air-material.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirMaterial: what a surface does to the air beside it: how much sound it
 * swallows, scatters and lets through in octave bands, how much air leaks
 * through it, and how it takes up heat.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_AIR_N_BANDS:
 *
 * Octave bands of the air systems: 63, 125, 250, 500, 1000, 2000, 4000 and
 * 8000 Hz.
 *
 * Since: 0.36
 */
#define LRG_AIR_N_BANDS (8)

/**
 * lrg_air_band_frequency:
 * @band: 0 to %LRG_AIR_N_BANDS - 1
 *
 * Returns: the middle of the octave band in Hz
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_band_frequency (guint band);

#define LRG_TYPE_AIR_MATERIAL (lrg_air_material_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirMaterial, lrg_air_material, LRG, AIR_MATERIAL, GObject)

/**
 * lrg_air_material_new:
 * @name: its name
 *
 * Creates a hard, tight material: 2 % absorption in every band, 10 %
 * scattering, 100 kg/m2, no leaks, the heat values of plaster.
 *
 * Returns: (transfer full): a new #LrgAirMaterial
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_material_new (const gchar *name);

/**
 * lrg_air_material_new_preset:
 * @preset: one of lrg_air_material_list_presets()
 *
 * A material from the built-in table.  Absorption at 125 Hz to 4 kHz is the
 * common table of coefficients of building materials (Sengpiel,
 * "RT60 coefficients"); the bands at 63 Hz and 8 kHz, which it does not have,
 * repeat their neighbours.  See docs/modules/air/materials.org.
 *
 * Returns: (transfer full) (nullable): a new material, %NULL for an unknown
 *   name
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_material_new_preset (const gchar *preset);

/**
 * lrg_air_material_new_guess:
 * @hint: (nullable): the name of a texture, a destruction material, a block
 *   or an object
 *
 * The preset whose name or usual synonym occurs in @hint ("Oak door" is
 * wood, "bricks_02.png" is brick), else plaster.
 *
 * Returns: (transfer full): a new material
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_material_new_guess (const gchar *hint);

/**
 * lrg_air_material_find_preset:
 * @hint: (nullable): a name
 *
 * Which preset a word in a name means: "Oak door" is `wood`, "bricks_02" is
 * `brick`.  lrg_air_material_new_guess() takes plaster where this finds nothing.
 *
 * Returns: (transfer none) (nullable): the name of a preset, %NULL when no word
 *   of @hint says anything
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_air_material_find_preset (const gchar *hint);

/**
 * lrg_air_material_list_presets:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of the
 *   built-in materials
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_air_material_list_presets (void);

/**
 * lrg_air_material_copy:
 * @self: an #LrgAirMaterial
 *
 * Returns: (transfer full): a copy that can be changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_material_copy (LrgAirMaterial *self);

/**
 * lrg_air_material_equal:
 * @self: an #LrgAirMaterial
 * @other: another one
 *
 * Returns: %TRUE when name and all values are the same
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_material_equal (LrgAirMaterial *self,
                                 LrgAirMaterial *other);

/**
 * lrg_air_material_get_name:
 * @self: an #LrgAirMaterial
 *
 * Returns: (transfer none): its name
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_air_material_get_name (LrgAirMaterial *self);

/**
 * lrg_air_material_get_absorption:
 * @self: an #LrgAirMaterial
 * @band: octave band
 *
 * The share of the energy of sound from all directions that does not come
 * back (random incidence, as measured in a reverberation room).
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_absorption (LrgAirMaterial *self,
                                        guint           band);

/**
 * lrg_air_material_set_absorption:
 * @self: an #LrgAirMaterial
 * @bands: (array fixed-size=8): the coefficients, 0 .. 1
 *
 * Sets lrg_air_material_get_absorption() of every band.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_absorption (LrgAirMaterial *self,
                                      const gfloat   *bands);

/**
 * lrg_air_material_get_reflection:
 * @self: an #LrgAirMaterial
 * @band: octave band
 *
 * Returns: the share of the energy that comes back: 1 - absorption
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_reflection (LrgAirMaterial *self,
                                        guint           band);

/**
 * lrg_air_material_get_scattering:
 * @self: an #LrgAirMaterial
 * @band: octave band
 *
 * The share of the reflected energy that leaves in all directions instead of
 * like from a mirror (ISO 17497-1).
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_scattering (LrgAirMaterial *self,
                                        guint           band);

/**
 * lrg_air_material_set_scattering:
 * @self: an #LrgAirMaterial
 * @bands: (array fixed-size=8): the coefficients, 0 .. 1
 *
 * Sets lrg_air_material_get_scattering() of every band.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_scattering (LrgAirMaterial *self,
                                      const gfloat   *bands);

/**
 * lrg_air_material_get_transmission:
 * @self: an #LrgAirMaterial
 * @band: octave band
 *
 * The share of the energy that passes through a wall of it, from its mass by
 * the field-incidence mass law: 20 log10 (m f) - 47 dB lost.  Resonances of
 * double walls and the dip at the critical frequency are not in it.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_transmission (LrgAirMaterial *self,
                                          guint           band);

/**
 * lrg_air_material_set_transmission:
 * @self: an #LrgAirMaterial
 * @bands: (array fixed-size=8) (nullable): shares of the energy, 0 .. 1; %NULL to go by
 *   the mass again
 *
 * Says what lrg_air_material_get_transmission() gives instead of the law of mass, for
 * walls that are stiff or double.  What leaks still comes on top.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_transmission (LrgAirMaterial *self,
                                        const gfloat   *bands);

/**
 * lrg_air_material_get_wall_mass:
 * @self: an #LrgAirMaterial
 *
 * Returns: the mass of a usual wall of it in kg per square metre
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_wall_mass (LrgAirMaterial *self);

/**
 * lrg_air_material_set_wall_mass:
 * @self: an #LrgAirMaterial
 * @mass: kg per square metre, more than 0
 *
 * Sets what lrg_air_material_get_transmission() follows from.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_wall_mass (LrgAirMaterial *self,
                                     gfloat          mass);

/**
 * lrg_air_material_get_leakage:
 * @self: an #LrgAirMaterial
 *
 * The open share of its area, through which gas and pressure pass: 0 for
 * concrete, some thousandths for a door in its frame, nearly 1 for a grille.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_material_get_leakage (LrgAirMaterial *self);

/**
 * lrg_air_material_set_leakage:
 * @self: an #LrgAirMaterial
 * @leakage: 0 .. 1
 *
 * Sets lrg_air_material_get_leakage().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_leakage (LrgAirMaterial *self,
                                   gfloat          leakage);

/**
 * lrg_air_material_get_thermal:
 * @self: an #LrgAirMaterial
 * @out_conductivity: (out) (optional): W/(m K)
 * @out_density: (out) (optional): kg/m3
 * @out_heat_capacity: (out) (optional): J/(kg K)
 *
 * How it takes heat from the air.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_get_thermal (LrgAirMaterial *self,
                                   gfloat         *out_conductivity,
                                   gfloat         *out_density,
                                   gfloat         *out_heat_capacity);

/**
 * lrg_air_material_set_thermal:
 * @self: an #LrgAirMaterial
 * @conductivity: W/(m K)
 * @density: kg/m3
 * @heat_capacity: J/(kg K)
 *
 * Sets lrg_air_material_get_thermal().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_material_set_thermal (LrgAirMaterial *self,
                                   gfloat          conductivity,
                                   gfloat          density,
                                   gfloat          heat_capacity);

G_END_DECLS
