/* lrg-change.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChange: a rule in a file by which one material becomes another: dough bread,
 * wet concrete stone, clay brick, soft steel hard steel, sugar caramel, ore metal.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_CHANGE_ERROR (lrg_change_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_change_error_quark (void);

/**
 * LrgChangeError:
 * @LRG_CHANGE_ERROR_INVALID: a file says something that cannot be
 * @LRG_CHANGE_ERROR_UNKNOWN: a step, law or phase nobody knows
 *
 * What may be wrong with a rule.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_CHANGE_ERROR_INVALID,
	LRG_CHANGE_ERROR_UNKNOWN
} LrgChangeError;

#define LRG_TYPE_CHANGE (lrg_change_get_type ())

/**
 * LrgChange:
 *
 * Phases, which are what a thing may be made of on the way, each with its
 * numbers, and steps from one to another, each by a law.  It does not change once
 * it is read; many things may share one.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgChange, lrg_change, LRG, CHANGE, GObject)

/**
 * LrgChangeCase:
 * @change: (transfer none): the rule
 * @step: which of its steps; its numbers are those of lrg_change_get_number()
 * @temperature: kelvin
 * @coldest: the lowest since what it comes from was made, in kelvin
 * @seconds: how long
 * @pressure: Pa from outside
 * @water: kg of water by kg of what it was made of, dry
 * @mixing: W/kg somebody kneads or stirs with
 * @share: how much of it is what the step begins with, by mass
 * @done: how much of it is what the step makes
 * @ripeness: a number that the rule's own law lets grow
 * @heat_capacity: J/K of 1 kg of it, water and all
 * @heat: J/kg the step takes
 * @memory: (nullable): a number the law may keep for this step and place
 *
 * What a law is asked about: one place in a thing, for a moment.
 *
 * Since: 0.36
 */
typedef struct
{
	LrgChange *change;
	guint      step;
	gdouble    temperature;
	gdouble    coldest;
	gdouble    seconds;
	gdouble    pressure;
	gdouble    water;
	gdouble    mixing;
	gdouble    share;
	gdouble    done;
	gdouble    ripeness;
	gdouble    heat_capacity;
	gdouble    heat;
	gdouble   *memory;
} LrgChangeCase;

/**
 * LrgChangeLawFunc:
 * @what: the case, good for this call
 * @user_data: data
 *
 * Says how much changes.
 *
 * Returns: the part, 0 to 1, of what the step begins with that is changed after
 *   @what's seconds.  A law of ripeness: what is added to it
 *
 * Since: 0.36
 */
typedef gdouble (*LrgChangeLawFunc) (const LrgChangeCase *what,
                                     gpointer             user_data);

/**
 * lrg_change_register_law:
 * @name: a name for files
 * @law: (scope notified) (closure user_data) (destroy destroy): the law
 * @user_data: given to @law
 * @destroy: (nullable): frees @user_data
 *
 * Adds a law, or puts another in the place of one.  The built-in ones came in the
 * same way: "arrhenius", "above", "nose", "cooling", "mixing", "pressing", "drying"
 * and, for ripeness, "tempering".  Main thread only.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_change_register_law (const gchar      *name,
                              LrgChangeLawFunc  law,
                              gpointer          user_data,
                              GDestroyNotify    destroy);

/**
 * lrg_change_list_laws:
 *
 * Returns: (transfer full) (array zero-terminated=1): their names, sorted
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_change_list_laws (void);

/**
 * LrgFlawCase:
 * @change: (transfer none): the rule
 * @flaw: which of its flaws; its numbers are those of
 *   lrg_change_get_flaw_number()
 * @temperature: kelvin
 * @water: kg/kg
 * @stress: Pa at that place, above 0: pulled, from being hotter, wetter or made of
 *   something else than the rest
 * @strength: Pa it holds there when pulled
 * @steam: kg/(m3 s) of water that boil there
 * @ice: kg/kg of its water that are frozen
 * @compression: Pa it holds there when pressed, 0 when nobody knows
 * @depth: m below the surface
 * @seconds: how long
 *
 * What a law of flaws is asked about.
 *
 * Since: 0.36
 */
typedef struct
{
	LrgChange *change;
	guint      flaw;
	gdouble    temperature;
	gdouble    water;
	gdouble    stress;
	gdouble    strength;
	gdouble    steam;
	gdouble    ice;
	gdouble    compression;
	gdouble    depth;
	gdouble    seconds;
} LrgFlawCase;

/**
 * LrgFlawLawFunc:
 * @what: the case, good for this call
 * @user_data: data
 *
 * Says how near something is to going wrong.
 *
 * Returns: 1 and more: it does
 *
 * Since: 0.36
 */
typedef gdouble (*LrgFlawLawFunc) (const LrgFlawCase *what,
                                   gpointer           user_data);

/**
 * lrg_change_register_flaw:
 * @name: a name for files
 * @law: (scope notified) (closure user_data) (destroy destroy): the law
 * @user_data: given to @law
 * @destroy: (nullable): frees @user_data
 *
 * Adds a way to go wrong.  "strain" and "steam" are there: what is pulled apart by
 * its own heat, shrinking or swelling cracks; what boils faster than it lets steam
 * out bursts.  Burning is no flaw but a step.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_change_register_flaw (const gchar    *name,
                               LrgFlawLawFunc  law,
                               gpointer        user_data,
                               GDestroyNotify  destroy);

/**
 * lrg_change_new_from_data:
 * @text: YAML
 * @length: bytes, -1 for all
 * @error: return location for an error
 *
 * Reads a rule; docs/modules/substance/change.org has the format.
 *
 * Returns: (transfer full) (nullable): the rule
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgChange * lrg_change_new_from_data (const gchar  *text,
                                      gssize        length,
                                      GError      **error);

/**
 * lrg_change_new_from_file:
 * @path: a file
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the rule of a file
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgChange * lrg_change_new_from_file (const gchar  *path,
                                      GError      **error);

/**
 * lrg_change_get_name:
 * @self: an #LrgChange
 *
 * Returns: (transfer none) (nullable): its name
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_change_get_name (LrgChange *self);

/**
 * lrg_change_get_n_phases:
 * @self: an #LrgChange
 *
 * Returns: how many phases it has
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_change_get_n_phases (LrgChange *self);

/**
 * lrg_change_get_phase:
 * @self: an #LrgChange
 * @index: which one
 *
 * Returns: (transfer none): its name
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_change_get_phase (LrgChange *self,
                                    guint      index);

/**
 * lrg_change_find_phase:
 * @self: an #LrgChange
 * @name: a name
 *
 * Returns: its index, -1 when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gint lrg_change_find_phase (LrgChange   *self,
                            const gchar *name);

/**
 * lrg_change_get_n_steps:
 * @self: an #LrgChange
 *
 * Returns: how many steps it has
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_change_get_n_steps (LrgChange *self);

/**
 * lrg_change_get_number:
 * @self: an #LrgChange
 * @step: one of its steps; the number of steps: its law of ripeness
 * @name: as in the file
 * @otherwise: what is taken when the file does not say it
 *
 * For laws.
 *
 * Returns: a number of a step
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_change_get_number (LrgChange   *self,
                               guint        step,
                               const gchar *name,
                               gdouble      otherwise);

/**
 * lrg_change_get_flaw_number:
 * @self: an #LrgChange
 * @flaw: one of its flaws
 * @name: as in the file
 * @otherwise: what is taken when the file does not say it
 *
 * For laws of flaws.
 *
 * Returns: a number of a flaw
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_change_get_flaw_number (LrgChange   *self,
                                    guint        flaw,
                                    const gchar *name,
                                    gdouble      otherwise);

/**
 * lrg_change_get_table:
 * @self: an #LrgChange
 * @step: one of its steps
 * @out_n_rows: (out): rows of three
 * @out_rows: (out) (transfer none) (array) (optional): the numbers, as long as
 *   @self lives
 *
 * The `times` of a step, for laws.
 *
 * Returns: %FALSE when it has none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_change_get_table (LrgChange      *self,
                               guint           step,
                               guint          *out_n_rows,
                               const gdouble **out_rows);

G_END_DECLS
