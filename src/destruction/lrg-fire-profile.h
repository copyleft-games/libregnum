/* lrg-fire-profile.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFireProfile: how one material burns and carries heat (plain data).
 * An #LrgFireSystem looks a profile up by the name of a destructible's
 * #LrgDestructionMaterial; the nine material presets have a profile each
 * (wood burns; concrete, brick, stone, glass, metal, ice, dirt and
 * plaster do not, but carry or block heat).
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
 * LrgFireProfile:
 * @flammability: 0 .. 1: how readily it burns. 0 never burns; otherwise
 *   it scales the burn rate (and with it the heat a burning cell makes)
 * @ignition_temperature: the temperature in K at which a cell holding
 *   this material starts to burn (wood: 573 K, about 300 °C)
 * @fuel_density: the energy in J a cubic metre of the material releases
 *   while it burns. This is the heat that stays in the simulated grid,
 *   not the material's real heat of combustion (most of a real fire's
 *   heat leaves with the smoke), so the values are about a hundredth of
 *   the textbook ones
 * @burn_rate: the fraction of a cell's fuel that burns each second at
 *   flammability 1 (0.05: a cell burns for 20 s)
 * @heat_release: 0 .. 1: the share of the burnt energy that heats the
 *   cell and, through it, its neighbours; the rest is lost
 * @conductivity: how fast heat moves through the material, in 1/s: the
 *   share of a temperature difference to a neighbouring cell that
 *   evens out each second (metal 3, wood 1, stone 0.12)
 * @flame_color: RGBA of the flames lrg_fire_system_draw() draws
 * @smoke_color: RGBA of its smoke
 *
 * How a material burns, a plain boxed struct. Make one with
 * lrg_fire_profile_new_preset() and change fields directly.
 *
 * Since: 0.17
 */
typedef struct
{
	gdouble flammability;
	gdouble ignition_temperature;
	gdouble fuel_density;
	gdouble burn_rate;
	gdouble heat_release;
	gdouble conductivity;
	guint8  flame_color[4];
	guint8  smoke_color[4];
} LrgFireProfile;

#define LRG_TYPE_FIRE_PROFILE (lrg_fire_profile_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_fire_profile_get_type (void) G_GNUC_CONST;

/**
 * lrg_fire_profile_new:
 *
 * Creates the profile of something that does not burn: flammability 0,
 * no fuel, conductivity 0.2 /s, orange flames and grey smoke.
 *
 * Returns: (transfer full): a new profile; free with
 *   lrg_fire_profile_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile *
lrg_fire_profile_new (void);

/**
 * lrg_fire_profile_new_preset:
 * @material_name: (nullable): the name of a material, usually one of
 *   lrg_destruction_material_list_presets()
 *
 * The built-in profile of a material preset: "wood" burns (flammability
 * 0.8, ignites at 573 K, 20 s a cell); "concrete", "brick", "stone",
 * "glass", "metal", "ice", "dirt" and "plaster" do not burn and differ in
 * conductivity (metal carries heat fast, stone and dirt block it). Any
 * other name (or %NULL) gives the profile of lrg_fire_profile_new():
 * does not burn.
 *
 * Returns: (transfer full): a new profile
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile *
lrg_fire_profile_new_preset (const gchar *material_name);

/**
 * lrg_fire_profile_copy:
 * @self: a profile
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile *
lrg_fire_profile_copy (const LrgFireProfile *self);

/**
 * lrg_fire_profile_free:
 * @self: (nullable): a profile
 *
 * Frees a profile.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_profile_free (LrgFireProfile *self);

/**
 * lrg_fire_profile_equal:
 * @a: a profile
 * @b: a profile
 *
 * Returns: %TRUE when every field is bit-for-bit equal
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_fire_profile_equal (const LrgFireProfile *a,
                        const LrgFireProfile *b);

/**
 * lrg_fire_profile_validate:
 * @self: a profile
 * @error: (nullable): return location for a #GError
 *
 * Checks every field: finite numbers, flammability and heat release in
 * 0 .. 1, an ignition temperature of 0 .. 100000 K, a fuel density of
 * 0 .. 1e15 J/m³, a burn rate of 0 .. 1000 /s and a conductivity of
 * 0 .. 1000 /s.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT naming the field
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_fire_profile_validate (const LrgFireProfile  *self,
                           GError               **error);

/**
 * lrg_fire_profile_burns:
 * @self: a profile
 *
 * Returns: %TRUE when a cell of this material can burn: flammability,
 *   fuel density and burn rate are all above 0
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_fire_profile_burns (const LrgFireProfile *self);

/**
 * lrg_fire_profile_to_data:
 * @self: a profile
 *
 * Writes the profile as a YAML document (`format: rfire`, the module's
 * %LRG_DESTRUCTION_FORMAT_VERSION, one key per field, colours as
 * `"#rrggbbaa"`). Numbers are written so that they read back bit for
 * bit.
 *
 * Returns: (transfer full): the text
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_fire_profile_to_data (const LrgFireProfile *self);

/**
 * lrg_fire_profile_new_from_data:
 * @data: YAML text made by lrg_fire_profile_to_data() or by hand
 * @length: the length of @data in bytes, or -1 when it is
 *   nul-terminated
 * @error: (nullable): return location for a #GError
 *
 * Reads a profile. `format` and `version` are required; an optional
 * `preset: <material name>` seeds every field before the document's own
 * keys; keys left out keep the value of lrg_fire_profile_new() (or of
 * the preset). Unknown keys are errors.
 *
 * Returns: (transfer full) (nullable): the profile, or %NULL with
 *   %LRG_DESTRUCTION_ERROR_PARSE (malformed text, an unknown key, a value
 *   out of range) or %LRG_DESTRUCTION_ERROR_VERSION
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile *
lrg_fire_profile_new_from_data (const gchar  *data,
                                gssize        length,
                                GError      **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgFireProfile, lrg_fire_profile_free)

G_END_DECLS
