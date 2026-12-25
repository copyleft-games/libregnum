/* lrg-ageing-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What of time and heat goes on in a game, how fast, and by which constants: for a
 * project, a level and a single thing.  Everything is off until somebody switches it on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_AGEING_SETTINGS (lrg_ageing_settings_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAgeingSettings, lrg_ageing_settings, LRG, AGEING_SETTINGS, GObject)

/**
 * lrg_ageing_settings_new:
 * @parent: (nullable): what counts where nothing is set here: those of the level for
 *   a thing, those of the project for a level; %NULL for the default ones
 *
 * Settings are numbers by name.  A part ("corrosion", "rot", "melting": see
 * lrg_ageing_settings_list_parts()) has its speed: 0 is off, 1 as in life, 10 ten times
 * as fast.  The others are the constants of the laws (lrg_ageing_settings_list_numbers())
 * with the real ones as defaults.  A law that a game registers is a part by its name.
 *
 * Returns: (transfer full): settings in which nothing is set
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_new (LrgAgeingSettings *parent);

/**
 * lrg_ageing_settings_get_default:
 *
 * Those of the project, for all that has none of its own.  In them every part is off
 * until the game, or the `ageing:` block of its `project.ryaml`, switches it on.
 *
 * Returns: (transfer none): the default ones
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_get_default (void);

/**
 * lrg_ageing_settings_set:
 * @self: an #LrgAgeingSettings
 * @name: a part or a constant
 * @value: a speed, or the constant in SI units; %NAN is ignored
 *
 * Set nothing while other threads look at things.  What has happened until now stays: things that know time are to be looked at first
 * (lrg_ageing_look()), or the time since then goes by the new settings.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_settings_set (LrgAgeingSettings *self,
                              const gchar       *name,
                              gdouble            value);

/**
 * lrg_ageing_settings_unset:
 * @self: an #LrgAgeingSettings
 * @name: a part or a constant
 *
 * From now on it is as in the parent.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_settings_unset (LrgAgeingSettings *self,
                                const gchar       *name);

/**
 * lrg_ageing_settings_is_set:
 * @self: an #LrgAgeingSettings
 * @name: a part or a constant
 *
 * Returns: whether it is set here and not taken from the parent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_settings_is_set (LrgAgeingSettings *self,
                                     const gchar       *name);

/**
 * lrg_ageing_settings_get:
 * @self: an #LrgAgeingSettings
 * @name: a part or a constant
 *
 * Returns: what counts here: set here, in a parent, or the default, which is 0 for
 *   parts and for names nobody knows
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_settings_get (LrgAgeingSettings *self,
                                 const gchar       *name);

/**
 * lrg_ageing_settings_set_all:
 * @self: an #LrgAgeingSettings
 * @speed: for all built-in parts; 0 switches all off
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_settings_set_all (LrgAgeingSettings *self,
                                  gdouble            speed);

/**
 * lrg_ageing_settings_list_parts:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all built-in parts
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_ageing_settings_list_parts (void);

/**
 * lrg_ageing_settings_list_numbers:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all constants
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_ageing_settings_list_numbers (void);

/**
 * lrg_ageing_settings_describe:
 * @name: a part or a constant
 * @out_unit: (out) (optional) (transfer none): its unit, "1" for a speed
 * @out_default: (out) (optional): its default
 *
 * Returns: (transfer none) (nullable): what it is, for people; %NULL for a name that is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_ageing_settings_describe (const gchar  *name,
                                            const gchar **out_unit,
                                            gdouble      *out_default);

/**
 * lrg_ageing_settings_load_data:
 * @self: an #LrgAgeingSettings
 * @data: YAML: a whole `project.ryaml` or anything else with an `ageing:` block, or what
 *   stands in such a block: names with numbers, or with `on` and `off`
 * @error: return location for a #GError
 *
 * Sets what is named there and leaves the rest.  A name that is no built-in one is taken
 * for that of a law of the game's own, with a word to the log.
 *
 * Returns: %FALSE with @error set, and nothing changed, when it cannot be read; %TRUE also
 *   when there is nothing about ageing in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_settings_load_data (LrgAgeingSettings  *self,
                                        const gchar        *data,
                                        GError            **error);

/**
 * lrg_ageing_settings_load_file:
 * @self: an #LrgAgeingSettings
 * @path: a file, as for lrg_ageing_settings_load_data()
 * @error: return location for a #GError
 *
 * Returns: %FALSE with @error set when it cannot be read
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ageing_settings_load_file (LrgAgeingSettings  *self,
                                        const gchar        *path,
                                        GError            **error);

/**
 * lrg_ageing_settings_to_data:
 * @self: an #LrgAgeingSettings
 *
 * Returns: (transfer full): the `ageing:` block with all that is set here, sorted
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_ageing_settings_to_data (LrgAgeingSettings *self);

/**
 * lrg_ageing_settings_get_for_world:
 * @world: (nullable): a level
 *
 * Returns: (transfer none): its settings: those of an `ageing-settings3d` in it, else
 *   those its project gave it, else the default ones
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_get_for_world (LrgWorld3D *world);

G_END_DECLS
