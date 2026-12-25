/* lrg-weight-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWeightSettings ("weight-settings3d"): what of weight is switched on, and its
 * constants.  Everything is off until a project, a level or a thing says otherwise.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgWeightSwitch:
 * @LRG_WEIGHT_SWITCH_AS_LEVEL: as the settings of the level or the project say
 * @LRG_WEIGHT_SWITCH_ON: on for this thing
 * @LRG_WEIGHT_SWITCH_OFF: off for this thing
 *
 * A switch of a single thing.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_WEIGHT_SWITCH_AS_LEVEL,
	LRG_WEIGHT_SWITCH_ON,
	LRG_WEIGHT_SWITCH_OFF
} LrgWeightSwitch;

LRG_AVAILABLE_IN_ALL
GType lrg_weight_switch_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_WEIGHT_SWITCH (lrg_weight_switch_get_type ())

/**
 * LrgWeightSettingsError:
 * @LRG_WEIGHT_SETTINGS_ERROR_PARSE: the text cannot be read
 * @LRG_WEIGHT_SETTINGS_ERROR_UNKNOWN: there is no such setting
 * @LRG_WEIGHT_SETTINGS_ERROR_RANGE: a value that cannot be
 *
 * What may be wrong with settings.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_WEIGHT_SETTINGS_ERROR_PARSE,
	LRG_WEIGHT_SETTINGS_ERROR_UNKNOWN,
	LRG_WEIGHT_SETTINGS_ERROR_RANGE
} LrgWeightSettingsError;

#define LRG_WEIGHT_SETTINGS_ERROR (lrg_weight_settings_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_weight_settings_error_quark (void);

#define LRG_TYPE_WEIGHT_SETTINGS (lrg_weight_settings_get_type ())

/**
 * LrgWeightSettings:
 *
 * The switches `weight`, `touching`, `moving`, `pushing` and `impacts`, all off, and
 * the constants with their real values.  As a component of an entity it holds for its
 * level, in place of those of the project as a whole.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWeightSettings, lrg_weight_settings, LRG, WEIGHT_SETTINGS, LrgComponent)

/**
 * lrg_weight_settings_new:
 *
 * Returns: (transfer full): everything off, all constants as in nature
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightSettings * lrg_weight_settings_new (void);

/**
 * lrg_weight_settings_get_project:
 *
 * Those of the project: of the `weight:` block of its `project.ryaml`, which is read
 * with its levels, and of what code and scripts set.
 *
 * Returns: (transfer none): the settings levels without their own go by
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightSettings * lrg_weight_settings_get_project (void);

/**
 * lrg_weight_settings_get:
 * @world: (nullable): a level
 *
 * Returns: (transfer none): those of the level when it has a "weight-settings3d" that
 *   is enabled, else those of the project
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightSettings * lrg_weight_settings_get (LrgWorld3D *world);

/**
 * lrg_weight_settings_reset:
 * @self: an #LrgWeightSettings
 *
 * Everything off, all constants as in nature.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_settings_reset (LrgWeightSettings *self);

/**
 * lrg_weight_settings_load:
 * @self: an #LrgWeightSettings
 * @text: YAML with a `weight:` block, at the top or below `project:`
 * @length: bytes, -1 when it ends with a zero
 * @error: (nullable): return location for a #GError
 *
 * Reads settings; what is not said is as in lrg_weight_settings_new(), also when
 * there is no such block.
 *
 * Returns: %FALSE, and nothing is changed, when something is wrong with it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_settings_load (LrgWeightSettings  *self,
                                   const gchar        *text,
                                   gssize              length,
                                   GError            **error);

/**
 * lrg_weight_settings_load_project:
 * @path: (type filename): a `project.ryaml`
 * @error: (nullable): return location for a #GError
 *
 * lrg_weight_settings_load() into lrg_weight_settings_get_project().  Loading a level
 * into an #LrgWorld3D does it with the project it is in.
 *
 * Returns: %FALSE, and nothing is changed, when something is wrong with it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_settings_load_project (const gchar  *path,
                                           GError      **error);

/**
 * lrg_weight_settings_to_text:
 * @self: an #LrgWeightSettings
 *
 * Returns: (transfer full): the block for a file: all switches, and the constants that
 *   are not as in nature
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_weight_settings_to_text (LrgWeightSettings *self);

/**
 * lrg_weight_settings_get_push_force:
 * @self: (nullable): settings, %NULL for nature
 * @traction: friction between shoe and floor
 * @braced: with the shoulder or the back, feet against something
 * @body_mass: of who pushes, kg
 *
 * lrg_handling_get_push_force() with the `push-` numbers of the settings.
 *
 * Returns: N
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_settings_get_push_force (LrgWeightSettings *self,
                                            gdouble            traction,
                                            gboolean           braced,
                                            gdouble            body_mass);

G_END_DECLS
