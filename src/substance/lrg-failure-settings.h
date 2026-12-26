/* lrg-failure-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFailureSettings: which parts of what happens under a load are switched on, and
 * with which numbers.  A thing asks its own, then those of its level, then those of
 * its project; what nobody switches on is off.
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

/**
 * LrgFailureSwitch:
 * @LRG_FAILURE_SWITCH_AS_ABOVE: as the level says, or the project; on when nobody does
 * @LRG_FAILURE_SWITCH_OFF: off, whatever is said above
 * @LRG_FAILURE_SWITCH_ON: on, whatever is said above
 *
 * A finer choice of a thing, a level or a project.  None of it counts unless the part
 * "breaking" is on there (#LrgSubstanceParts), which is the one switch.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_FAILURE_SWITCH_AS_ABOVE,
	LRG_FAILURE_SWITCH_OFF,
	LRG_FAILURE_SWITCH_ON
} LrgFailureSwitch;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_switch_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_SWITCH (lrg_failure_switch_get_type ())

/**
 * LrgFailurePart:
 * @LRG_FAILURE_PART_OUTCOMES: a bullet or a blow fares as the material lets it: it
 *   sticks, flattens, bounces, is pushed back
 * @LRG_FAILURE_PART_SCARS: the thing keeps what happened to it: dents, holes, craters,
 *   cracks; it can fall to pieces
 * @LRG_FAILURE_PART_THROUGH: a bullet goes on through what it got through, with what is
 *   left of it
 * @LRG_FAILURE_PART_SPLINTERS: pieces fly off, with weight
 * @LRG_FAILURE_PART_DUST: what crumbles makes dust
 * @LRG_FAILURE_PART_EVERYTHING: things without a `failure-panel3d` of their own take part
 *   too, when a `weight3d` says what they are made of; for levels and projects
 *
 * Parts of what happens under a load.  Each works without the others.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_FAILURE_PART_OUTCOMES,
	LRG_FAILURE_PART_SCARS,
	LRG_FAILURE_PART_THROUGH,
	LRG_FAILURE_PART_SPLINTERS,
	LRG_FAILURE_PART_DUST,
	LRG_FAILURE_PART_EVERYTHING
} LrgFailurePart;

LRG_AVAILABLE_IN_ALL
GType lrg_failure_part_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FAILURE_PART (lrg_failure_part_get_type ())

#define LRG_TYPE_FAILURE_SETTINGS (lrg_failure_settings_get_type ())

/**
 * LrgFailureSettings:
 *
 * Switches, factors and constants, all of them properties too.  New ones say nothing:
 * every switch is "as-above", every factor 0, which also means as above.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureSettings, lrg_failure_settings, LRG, FAILURE_SETTINGS, GObject)

LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_settings_new (void);

/**
 * lrg_failure_settings_new_resolved:
 * @thing: (nullable): of the thing itself
 * @level: (nullable): of its level
 * @project: (nullable): of its project
 *
 * What holds for a thing: of each value the first that is said; what nobody says is off,
 * a factor of 1, the real constant.
 *
 * Returns: (transfer full): settings in which everything is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_settings_new_resolved (LrgFailureSettings *thing,
                                                        LrgFailureSettings *level,
                                                        LrgFailureSettings *project);

/**
 * lrg_failure_settings_set_switch:
 * @self: an #LrgFailureSettings
 * @part: which part of it
 * @state: on, off, or as it is said above: by the level, then by the project
 *
 * Switches one part.  All are as above at first: where nobody says anything they go with
 * the part "breaking" (#LrgSubstanceParts).
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_settings_set_switch (LrgFailureSettings *self,
                                      LrgFailurePart      part,
                                      LrgFailureSwitch    state);

/**
 * lrg_failure_settings_get_switch:
 * @self: an #LrgFailureSettings
 * @part: which part of it
 *
 * What is said here, not what holds in the end: see lrg_failure_settings_is_on().
 *
 * Returns: its switch
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSwitch lrg_failure_settings_get_switch (LrgFailureSettings *self,
                                                  LrgFailurePart      part);

/**
 * lrg_failure_settings_is_on:
 * @self: (nullable): settings, as a rule resolved ones
 * @part: a part
 *
 * Returns: whether it is switched on here; "as-above" is not
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_settings_is_on (LrgFailureSettings *self,
                                     LrgFailurePart      part);

/**
 * lrg_failure_settings_set_all:
 * @self: an #LrgFailureSettings
 * @state: for the five parts that say what happens; %LRG_FAILURE_PART_EVERYTHING, which
 *   says to what, is left as it is
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_settings_set_all (LrgFailureSettings *self,
                                   LrgFailureSwitch    state);

/**
 * lrg_failure_settings_list_constants:
 *
 * Returns: (transfer full) (array zero-terminated=1): names of the constants of the laws
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_failure_settings_list_constants (void);

/**
 * lrg_failure_settings_describe_constant:
 * @name: a name of a constant
 * @value: (out) (optional): its real value
 *
 * Returns: (transfer none) (nullable): what it is and where it is from
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_failure_settings_describe_constant (const gchar *name,
                                                      gdouble     *value);

/**
 * lrg_failure_settings_set_constant:
 * @self: an #LrgFailureSettings
 * @name: a name of a constant
 * @value: another value, %NAN for as above
 *
 * Returns: %FALSE when there is none of that name, or the value makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_settings_set_constant (LrgFailureSettings *self,
                                            const gchar        *name,
                                            gdouble             value);

/**
 * lrg_failure_settings_get_constant:
 * @self: (nullable): an #LrgFailureSettings
 * @name: a name of a constant
 *
 * Returns: what is said here, or the real value
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_failure_settings_get_constant (LrgFailureSettings *self,
                                           const gchar        *name);

/**
 * lrg_failure_settings_load_from_data:
 * @self: an #LrgFailureSettings
 * @data: YAML: a project file with a `failure:` block at its root or under `project:`,
 *   or the block itself
 * @length: bytes, or -1
 * @error: (nullable): return location for a #GError
 *
 * Reads what is there and leaves the rest; without a block nothing changes.
 *
 * Returns: %FALSE when a name or value makes no sense; nothing has changed then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_settings_load_from_data (LrgFailureSettings  *self,
                                              const gchar         *data,
                                              gssize               length,
                                              GError             **error);

/**
 * lrg_failure_settings_load_from_file:
 * @self: an #LrgFailureSettings
 * @path: (type filename): a file as lrg_failure_settings_load_from_data() reads it
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE when it cannot be read or a name or value makes no sense; nothing has
 *   changed then
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_settings_load_from_file (LrgFailureSettings  *self,
                                              const gchar         *path,
                                              GError             **error);

/**
 * lrg_failure_settings_to_data:
 * @self: an #LrgFailureSettings
 *
 * Returns: (transfer full): a `failure:` block with what is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_failure_settings_to_data (LrgFailureSettings *self);

/**
 * lrg_failure_settings_set_project:
 * @world: a world
 * @settings: (nullable): those of its project
 *
 * A level that is loaded brings those of the `project.ryaml` above it, unless there are
 * some already.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_settings_set_project (LrgWorld3D         *world,
                                       LrgFailureSettings *settings);

LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_settings_get_project (LrgWorld3D *world);

/**
 * lrg_failure_settings_set_level:
 * @world: a world
 * @settings: (nullable): those of the level; `failure3d` in a level does this
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_settings_set_level (LrgWorld3D         *world,
                                     LrgFailureSettings *settings);

LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_settings_get_level (LrgWorld3D *world);

G_END_DECLS
