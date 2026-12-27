/* lrg-species.h - what kind of animal, or person
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that the ones of a kind have in common: body, senses, needs, fears and food.  Files
 * end in .creature.yaml.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_SPECIES_ERROR:
 *
 * Errors of #LrgSpecies, of #LrgSpeciesError.
 *
 * Since: 0.43
 */
#define LRG_SPECIES_ERROR (lrg_species_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_species_error_quark (void);

/**
 * LrgSpeciesError:
 * @LRG_SPECIES_ERROR_FILE: the file cannot be read, or is no creature
 * @LRG_SPECIES_ERROR_NAME: there is no such key
 * @LRG_SPECIES_ERROR_VALUE: a value that it cannot have
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_SPECIES_ERROR_FILE,
	LRG_SPECIES_ERROR_NAME,
	LRG_SPECIES_ERROR_VALUE
} LrgSpeciesError;

LRG_AVAILABLE_IN_ALL
GType lrg_species_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SPECIES_ERROR (lrg_species_error_get_type ())

#define LRG_TYPE_SPECIES (lrg_species_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSpecies, lrg_species, LRG, SPECIES, GObject)

/**
 * lrg_species_new:
 * @name: what it is called, as "deer"
 *
 * An animal with the numbers of a deer, that eats nothing yet and fears nothing.
 *
 * Returns: (transfer full): a new #LrgSpecies
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgSpecies * lrg_species_new (const gchar *name);

/**
 * lrg_species_new_from_data:
 * @data: the text of a .creature.yaml file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgSpecies, or %NULL with
 *   %LRG_SPECIES_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgSpecies * lrg_species_new_from_data (const gchar  *data,
                                        GError      **error);

/**
 * lrg_species_new_from_file:
 * @path: a .creature.yaml file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgSpecies, or %NULL with
 *   %LRG_SPECIES_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgSpecies * lrg_species_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_species_new_named:
 * @name: what it is called: "deer"
 * @error: (nullable): return location for a #GError
 *
 * Reads NAME.creature.yaml from the first folder that has it: those of the environment
 * variable `LRG_CREATURE_PATH`, `libregnum/creatures` of the user's data, `creatures` or
 * `data/creatures` beside the program, and the installed one.
 *
 * Returns: (transfer full) (nullable): a new #LrgSpecies, or %NULL with
 *   %LRG_SPECIES_ERROR
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgSpecies * lrg_species_new_named (const gchar  *name,
                                    GError      **error);

/**
 * lrg_species_to_data:
 * @self: an #LrgSpecies
 *
 * Returns: (transfer full): what lrg_species_new_from_data() reads back; what is as in a
 *   new one is left out
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_species_to_data (LrgSpecies *self);

/**
 * lrg_species_get_name:
 * @self: an #LrgSpecies
 *
 * Returns: (transfer none): what it is called
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_species_get_name (LrgSpecies *self);

/**
 * lrg_species_list_numbers:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all numbers, as "mass"
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_species_list_numbers (void);

/**
 * lrg_species_describe_number:
 * @name: one of lrg_species_list_numbers()
 * @out_unit: (out) (optional) (transfer none): its unit, "" for none
 * @out_words: (out) (optional) (transfer none): what it is
 * @out_least: (out) (optional): the least it can be
 * @out_most: (out) (optional): the most it can be
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_species_describe_number (const gchar  *name,
                                      const gchar **out_unit,
                                      const gchar **out_words,
                                      gdouble      *out_least,
                                      gdouble      *out_most);

/**
 * lrg_species_get_number:
 * @self: an #LrgSpecies
 * @name: one of lrg_species_list_numbers()
 *
 * Returns: that number, %NAN when there is none of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_species_get_number (LrgSpecies  *self,
                                const gchar *name);

/**
 * lrg_species_set_number:
 * @self: an #LrgSpecies
 * @name: one of lrg_species_list_numbers()
 * @value: what it is from now on, for all of its kind
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with %LRG_SPECIES_ERROR_NAME or %LRG_SPECIES_ERROR_VALUE
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_species_set_number (LrgSpecies   *self,
                                 const gchar  *name,
                                 gdouble       value,
                                 GError      **error);

/**
 * lrg_species_set_food:
 * @self: an #LrgSpecies
 * @food: (nullable) (array zero-terminated=1): what it eats: kinds of food that places
 *   have, as "grass", and names of species that it hunts
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_species_set_food (LrgSpecies          *self,
                           const gchar * const *food);

/**
 * lrg_species_get_food:
 * @self: an #LrgSpecies
 *
 * Returns: (transfer none) (array zero-terminated=1): what it eats, the best first
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_species_get_food (LrgSpecies *self);

/**
 * lrg_species_eats:
 * @self: an #LrgSpecies
 * @what: a kind of food, or the name of a species
 *
 * Returns: whether it eats that
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_species_eats (LrgSpecies  *self,
                           const gchar *what);

/**
 * lrg_species_set_fear:
 * @self: an #LrgSpecies
 * @what: the name of a species, or "fire", "gas", "blast", "shot", "shock", "deep-water"
 *   or whatever a game calls out
 * @fear: 0 for none, 1 for deadly fear
 *
 * Who is eaten by a species fears it: that need not be said unless it is otherwise.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_species_set_fear (LrgSpecies  *self,
                           const gchar *what,
                           gdouble      fear);

/**
 * lrg_species_get_fear:
 * @self: an #LrgSpecies
 * @what: see lrg_species_set_fear()
 *
 * Returns: 0 to 1, or -1 when nothing was said about it
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_species_get_fear (LrgSpecies  *self,
                              const gchar *what);

/**
 * lrg_species_list_fears:
 * @self: an #LrgSpecies
 *
 * Returns: (transfer full) (array zero-terminated=1): all that something was said about,
 *   in the order of the alphabet; for g_strfreev()
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_species_list_fears (LrgSpecies *self);

/**
 * lrg_species_set_text:
 * @self: an #LrgSpecies
 * @name: "mind", the file of a behaviour tree that decides for it, "anatomy", the file
 *   with what a bullet finds in it, or "call", the sound it makes
 * @text: (nullable): what it is
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with %LRG_SPECIES_ERROR_NAME for another name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_species_set_text (LrgSpecies   *self,
                               const gchar  *name,
                               const gchar  *text,
                               GError      **error);

/**
 * lrg_species_get_text:
 * @self: an #LrgSpecies
 * @name: see lrg_species_set_text()
 *
 * Returns: (transfer none) (nullable): what it is
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_species_get_text (LrgSpecies  *self,
                                    const gchar *name);

G_END_DECLS
