/* lrg-settings-group.h - Abstract base class for settings groups
 *
 * Copyright 2025 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#ifndef LRG_SETTINGS_GROUP_H
#define LRG_SETTINGS_GROUP_H

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_SETTINGS_GROUP (lrg_settings_group_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgSettingsGroup, lrg_settings_group, LRG, SETTINGS_GROUP, GObject)

/**
 * LrgSettingsGroupClass:
 * @parent_class: the parent class
 * @apply: Apply the current settings to the engine/system
 * @reset: Reset all settings to their default values
 * @get_group_name: Get the group name used in serialization
 * @serialize: Serialize settings to a GVariant
 * @deserialize: Deserialize settings from a GVariant
 *
 * The virtual function table for #LrgSettingsGroup.
 *
 * Subclasses must implement all virtual methods to provide
 * their specific settings behavior.
 */
struct _LrgSettingsGroupClass
{
    GObjectClass parent_class;

    /*< public >*/

    /**
     * LrgSettingsGroupClass::apply:
     * @self: an #LrgSettingsGroup
     *
     * Applies the current settings to the engine or system.
     * Subclasses should override this to apply their specific
     * settings (e.g., graphics settings apply to renderer).
     */
    void         (*apply)          (LrgSettingsGroup *self);

    /**
     * LrgSettingsGroupClass::reset:
     * @self: an #LrgSettingsGroup
     *
     * Resets all settings in this group to their default values.
     */
    void         (*reset)          (LrgSettingsGroup *self);

    /**
     * LrgSettingsGroupClass::get_group_name:
     * @self: an #LrgSettingsGroup
     *
     * Gets the group name used for serialization (e.g., "graphics", "audio").
     *
     * Returns: (transfer none): The group name string
     */
    const gchar *(*get_group_name) (LrgSettingsGroup *self);

    /**
     * LrgSettingsGroupClass::serialize:
     * @self: an #LrgSettingsGroup
     * @error: (nullable): return location for error
     *
     * Serializes the settings to a #GVariant dictionary.
     *
     * Returns: (transfer full) (nullable): A new #GVariant, or %NULL on error
     */
    GVariant    *(*serialize)      (LrgSettingsGroup  *self,
                                    GError           **error);

    /**
     * LrgSettingsGroupClass::deserialize:
     * @self: an #LrgSettingsGroup
     * @data: the #GVariant containing settings data
     * @error: (nullable): return location for error
     *
     * Deserializes settings from a #GVariant dictionary.
     *
     * Returns: %TRUE on success, %FALSE on error
     */
    gboolean     (*deserialize)    (LrgSettingsGroup  *self,
                                    GVariant          *data,
                                    GError           **error);

    /*< private >*/
    gpointer _reserved[8];
};

/**
 * lrg_settings_group_apply:
 * @self: an #LrgSettingsGroup
 *
 * Applies the current settings to the engine or system.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_settings_group_apply (LrgSettingsGroup *self);

/**
 * lrg_settings_group_reset:
 * @self: an #LrgSettingsGroup
 *
 * Resets all settings in this group to their default values.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_settings_group_reset (LrgSettingsGroup *self);

/**
 * lrg_settings_group_get_group_name:
 * @self: an #LrgSettingsGroup
 *
 * Gets the group name used for serialization.
 *
 * Returns: (transfer none): The group name string
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_settings_group_get_group_name (LrgSettingsGroup *self);

/**
 * lrg_settings_group_serialize:
 * @self: an #LrgSettingsGroup
 * @error: (nullable): return location for error
 *
 * Serializes the settings group to a #GVariant.
 *
 * Returns: (transfer full) (nullable): A new #GVariant dictionary, or %NULL on error
 */
LRG_AVAILABLE_IN_ALL
GVariant *
lrg_settings_group_serialize (LrgSettingsGroup  *self,
                              GError           **error);

/**
 * lrg_settings_group_deserialize:
 * @self: an #LrgSettingsGroup
 * @data: the #GVariant containing settings data
 * @error: (nullable): return location for error
 *
 * Deserializes settings from a #GVariant dictionary.
 *
 * Returns: %TRUE on success, %FALSE on error
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_settings_group_deserialize (LrgSettingsGroup  *self,
                                GVariant          *data,
                                GError           **error);

/**
 * lrg_settings_group_is_dirty:
 * @self: an #LrgSettingsGroup
 *
 * Checks if the settings have been modified since last save/load.
 *
 * Returns: %TRUE if settings have been modified
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_settings_group_is_dirty (LrgSettingsGroup *self);

/**
 * lrg_settings_group_mark_dirty:
 * @self: an #LrgSettingsGroup
 *
 * Marks the settings group as modified.
 */
LRG_AVAILABLE_IN_ALL
void
lrg_settings_group_mark_dirty (LrgSettingsGroup *self);

/**
 * lrg_settings_group_mark_clean:
 * @self: an #LrgSettingsGroup
 *
 * Marks the settings group as unmodified (saved).
 */
LRG_AVAILABLE_IN_ALL
void
lrg_settings_group_mark_clean (LrgSettingsGroup *self);

/**
 * lrg_settings_group_lookup_int:
 * @dict: an `a{sv}` #GVariant, as given to a deserialize vfunc
 * @key: the entry's key
 * @value: (out): where the integer goes
 *
 * Reads a whole number from @dict whatever numeric type it came back
 * as: settings files keep no integer width (JSON-GLib reads every
 * integer as `x`) and no integer/double distinction (a YAML or JSON
 * round trip can turn `1` into `1.0` or the other way), so a
 * deserializer that asks g_variant_lookup_value() for one exact type
 * silently misses values.  A double is rounded; a value out of #gint's
 * range is refused.
 *
 * Returns: %TRUE when @key holds a number that fits a #gint (@value
 *   set); %FALSE otherwise (@value untouched)
 *
 * Since: 0.14.2
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_settings_group_lookup_int (GVariant    *dict,
                               const gchar *key,
                               gint        *value);

/**
 * lrg_settings_group_lookup_double:
 * @dict: an `a{sv}` #GVariant, as given to a deserialize vfunc
 * @key: the entry's key
 * @value: (out): where the number goes
 *
 * Reads a number from @dict as a double whatever numeric type it came
 * back as: a double written as `1.0` can come back from a settings file
 * as the integer `1`, which g_variant_lookup_value() with
 * %G_VARIANT_TYPE_DOUBLE does not find.
 *
 * Returns: %TRUE when @key holds a number (@value set); %FALSE
 *   otherwise (@value untouched)
 *
 * Since: 0.14.2
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_settings_group_lookup_double (GVariant    *dict,
                                  const gchar *key,
                                  gdouble     *value);

G_END_DECLS

#endif /* LRG_SETTINGS_GROUP_H */
