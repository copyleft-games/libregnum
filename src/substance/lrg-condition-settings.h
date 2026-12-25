/* lrg-condition-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionSettings: whether anything is remembered of things, what of it, how
 * finely, and how fast time works on it.  Off until somebody switches it on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_CONDITION_SETTINGS (lrg_condition_settings_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionSettings, lrg_condition_settings, LRG, CONDITION_SETTINGS, GObject)

/**
 * lrg_condition_settings_new:
 *
 * Everything off, and each number as it is in the real world.  Set
 * #LrgConditionSettings:enabled and #LrgConditionSettings:kinds to switch it on.
 *
 * Returns: (transfer full): new #LrgConditionSettings
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSettings * lrg_condition_settings_new (void);

/**
 * lrg_condition_settings_new_for_project:
 * @directory: (type filename): the folder with the `project.ryaml`
 * @error: return location for a #GError
 *
 * Reads the root block `condition:` of a project.  Without a block, or without a
 * project, everything is off.
 *
 * Returns: (transfer full) (nullable): the settings, %NULL when the block makes no
 *   sense
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSettings * lrg_condition_settings_new_for_project (const gchar  *directory,
                                                               GError      **error);

/**
 * lrg_condition_settings_copy:
 * @self: #LrgConditionSettings
 *
 * For a level or a thing that has some of it another way: copy those of the project
 * and lrg_condition_settings_apply_data() what is different.
 *
 * Returns: (transfer full): the same once more
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSettings * lrg_condition_settings_copy (LrgConditionSettings *self);

/**
 * lrg_condition_settings_apply_data:
 * @self: #LrgConditionSettings
 * @data: YAML: names of properties and their values; `kinds` is a list or a text
 * @length: of @data, or -1
 * @error: return location for a #GError
 *
 * Sets what is named in @data and leaves the rest.
 *
 * Returns: %FALSE when a name is unknown or a value makes no sense; then nothing is
 *   changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_settings_apply_data (LrgConditionSettings  *self,
                                            const gchar           *data,
                                            gssize                 length,
                                            GError               **error);

/**
 * lrg_condition_settings_to_data:
 * @self: #LrgConditionSettings
 *
 * Returns: (transfer full): what is not as at first, for
 *   lrg_condition_settings_apply_data()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_condition_settings_to_data (LrgConditionSettings *self);

/**
 * lrg_condition_settings_set_kind:
 * @self: #LrgConditionSettings
 * @name: a channel, a liquid or a layer: "water", "rust", "mud"
 * @on: whether it is remembered
 *
 * Switches one kind.  "water" stands for what is in a thing and for what lies on it
 * ("film").
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_settings_set_kind (LrgConditionSettings *self,
                                      const gchar          *name,
                                      gboolean              on);

/**
 * lrg_condition_settings_has_kind:
 * @self: #LrgConditionSettings
 * @name: a channel, a liquid or a layer
 *
 * Returns: whether it is remembered: @self is enabled, and has it or "all"
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_settings_has_kind (LrgConditionSettings *self,
                                          const gchar          *name);

G_END_DECLS
