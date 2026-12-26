/* lrg-wound-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWoundSettings: how much of wounds and blood is seen, what of it, and in what
 * colour; for a project, a level or a single person.  Whether there are any at all say
 * two parts of the material system (LrgSubstanceParts): "wounds" and "bleeding".  Off
 * until somebody switches them on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/**
 * LrgWoundSwitch:
 * @LRG_WOUND_SWITCH_AS_ABOVE: as the level says, or the project; on when nobody does
 * @LRG_WOUND_SWITCH_OFF: off, whatever is said above
 * @LRG_WOUND_SWITCH_ON: on, whatever is said above
 *
 * One of the finer choices: it counts only where the part "wounds" is on.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_WOUND_SWITCH_AS_ABOVE,
	LRG_WOUND_SWITCH_OFF,
	LRG_WOUND_SWITCH_ON
} LrgWoundSwitch;

LRG_AVAILABLE_IN_ALL
GType lrg_wound_switch_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WOUND_SWITCH (lrg_wound_switch_get_type ())

/**
 * LrgWoundLevel:
 * @LRG_WOUND_LEVEL_AS_ABOVE: as is said above; full when nobody says anything
 * @LRG_WOUND_LEVEL_NONE: nothing is seen, whatever is switched on; numbers and signals
 *   are still there
 * @LRG_WOUND_LEVEL_LITTLE: a stain and a few drops: a quarter of the blood, no spatter
 * @LRG_WOUND_LEVEL_FULL: as it is
 *
 * How much is shown.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_WOUND_LEVEL_AS_ABOVE,
	LRG_WOUND_LEVEL_NONE,
	LRG_WOUND_LEVEL_LITTLE,
	LRG_WOUND_LEVEL_FULL
} LrgWoundLevel;

LRG_AVAILABLE_IN_ALL
GType lrg_wound_level_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WOUND_LEVEL (lrg_wound_level_get_type ())

/**
 * LrgWoundPart:
 * @LRG_WOUND_PART_DROPS: spatter at the hit, drops that fall, stains where they land
 * @LRG_WOUND_PART_SOAKING: clothes soak, stain and dry; streaks on skin
 * @LRG_WOUND_PART_POOLS: what gathers on the floor
 * @LRG_WOUND_PART_SMEARS: soles, hands and bodies smear it and carry prints
 *
 * What is shown of it.  Each works without the others: what has no place to go is
 * counted, not shown.
 *
 * Since: 0.38
 */
typedef enum
{
	LRG_WOUND_PART_DROPS,
	LRG_WOUND_PART_SOAKING,
	LRG_WOUND_PART_POOLS,
	LRG_WOUND_PART_SMEARS
} LrgWoundPart;

LRG_AVAILABLE_IN_ALL
GType lrg_wound_part_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WOUND_PART (lrg_wound_part_get_type ())

#define LRG_TYPE_WOUND_SETTINGS (lrg_wound_settings_get_type ())

/**
 * LrgWoundSettings:
 *
 * Finer choices, the level, the colour and limits, all of them properties too.  New
 * ones say nothing: all is "as-above", numbers are 0, which also means as above.  The
 * constants of the laws are here for whoever works without a level; in files they are
 * settings of the parts "wounds" and "bleeding".
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWoundSettings, lrg_wound_settings, LRG, WOUND_SETTINGS, GObject)

/**
 * lrg_wound_settings_new:
 *
 * Returns: (transfer full): settings that choose nothing
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_settings_new (void);

/**
 * lrg_wound_settings_new_resolved:
 * @thing: (nullable): who it is about, an #LrgEntity3D or an #LrgWorld3D: asked for the
 *   parts "wounds" and "bleeding", their factors (how much is shown, how fast it goes)
 *   and their settings
 * @person: (nullable): of the person
 * @level: (nullable): of the level
 * @project: (nullable): of the project
 *
 * What holds for somebody: of each value the first that is said.  What nobody says is a
 * finer choice that is on, the full level, the real colour, the real constant.
 *
 * Returns: (transfer full): settings in which everything is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_settings_new_resolved (GObject          *thing,
                                                    LrgWoundSettings *person,
                                                    LrgWoundSettings *level,
                                                    LrgWoundSettings *project);

/**
 * lrg_wound_settings_set_switch:
 * @self: an #LrgWoundSettings
 * @part: a part
 * @state: on, off or as above
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_settings_set_switch (LrgWoundSettings *self,
                                    LrgWoundPart      part,
                                    LrgWoundSwitch    state);

/**
 * lrg_wound_settings_get_switch:
 * @self: an #LrgWoundSettings
 * @part: a part
 *
 * Returns: what was chosen here for it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundSwitch lrg_wound_settings_get_switch (LrgWoundSettings *self,
                                              LrgWoundPart      part);

/**
 * lrg_wound_settings_set_all:
 * @self: an #LrgWoundSettings
 * @state: for all four
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_settings_set_all (LrgWoundSettings *self,
                                 LrgWoundSwitch    state);

/**
 * lrg_wound_settings_is_on:
 * @self: (nullable): settings, as a rule resolved ones
 * @part: a part
 *
 * Returns: whether "wounds" was on for whom it was resolved, and this is not switched off
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_settings_is_on (LrgWoundSettings *self,
                                   LrgWoundPart      part);

/**
 * lrg_wound_settings_is_shown:
 * @self: (nullable): settings, as a rule resolved ones
 * @part: a part
 *
 * Returns: whether it is on, the level is not "none", and the colour is not "dust"
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_settings_is_shown (LrgWoundSettings *self,
                                      LrgWoundPart      part);

/**
 * lrg_wound_settings_set_level:
 * @self: an #LrgWoundSettings
 * @level: how much is shown
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_settings_set_level (LrgWoundSettings *self,
                                   LrgWoundLevel     level);

/**
 * lrg_wound_settings_get_level:
 * @self: an #LrgWoundSettings
 *
 * Returns: how much is seen
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundLevel lrg_wound_settings_get_level (LrgWoundSettings *self);

/**
 * lrg_wound_settings_set_color:
 * @self: an #LrgWoundSettings
 * @color: (nullable): "#rrggbb" of a thick layer of it while it is fresh, "dust" for
 *   dust instead of blood, "real" for real blood, %NULL for as above
 *
 * Another colour does not turn brown.
 *
 * Returns: %FALSE when that is no colour
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_settings_set_color (LrgWoundSettings *self,
                                       const gchar      *color);

LRG_AVAILABLE_IN_ALL
const gchar * lrg_wound_settings_get_color (LrgWoundSettings *self);

/**
 * lrg_wound_settings_list_constants:
 *
 * Returns: (transfer full) (array zero-terminated=1): names of the constants of the laws
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_wound_settings_list_constants (void);

/**
 * lrg_wound_settings_describe_constant:
 * @name: a name of a constant
 * @value: (out) (optional): its real value
 *
 * Returns: (transfer none) (nullable): what it is and where it is from
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_wound_settings_describe_constant (const gchar *name,
                                                    gdouble     *value);

/**
 * lrg_wound_settings_set_constant:
 * @self: an #LrgWoundSettings
 * @name: a name of a constant
 * @value: another value, %NAN for as above
 *
 * Returns: %FALSE when there is none of that name, or the value makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_settings_set_constant (LrgWoundSettings *self,
                                          const gchar      *name,
                                          gdouble           value);

/**
 * lrg_wound_settings_get_constant:
 * @self: (nullable): an #LrgWoundSettings
 * @name: a name of a constant
 *
 * Returns: what is said here, or the real value; %NAN when there is none of that name
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wound_settings_get_constant (LrgWoundSettings *self,
                                         const gchar      *name);

/**
 * lrg_wound_settings_load_from_data:
 * @self: an #LrgWoundSettings
 * @data: YAML: a project file with a `wounds:` block at its root or under `project:`,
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
gboolean lrg_wound_settings_load_from_data (LrgWoundSettings  *self,
                                            const gchar       *data,
                                            gssize             length,
                                            GError           **error);

/**
 * lrg_wound_settings_load_from_file:
 * @self: an #LrgWoundSettings
 * @path: (type filename): a file with a `wounds:` block
 * @error: (nullable): return location for an error
 *
 * Returns: %FALSE and nothing changed when it is not one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_settings_load_from_file (LrgWoundSettings  *self,
                                            const gchar       *path,
                                            GError           **error);

/**
 * lrg_wound_settings_to_data:
 * @self: an #LrgWoundSettings
 *
 * Returns: (transfer full): a `wounds:` block with what is said
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_wound_settings_to_data (LrgWoundSettings *self);

/**
 * lrg_wound_settings_set_project_of:
 * @world: a world
 * @settings: (nullable): those of its project
 *
 * A level that is loaded brings those of the `project.ryaml` above it, unless there are
 * some already.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_settings_set_project_of (LrgWorld3D       *world,
                                        LrgWoundSettings *settings);

LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_settings_get_project_of (LrgWorld3D *world);

/**
 * lrg_wound_settings_set_level_of:
 * @world: a world
 * @settings: (nullable): those of the level; `wounds3d` in a level does this
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_settings_set_level_of (LrgWorld3D       *world,
                                      LrgWoundSettings *settings);

LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_settings_get_level_of (LrgWorld3D *world);

G_END_DECLS
