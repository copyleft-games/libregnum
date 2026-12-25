/* lrg-ageing-settings-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `ageing-settings3d`: what of time and heat goes on in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../world3d/lrg-world3d.h"
#include "../ecs/lrg-component.h"
#include "lrg-ageing-settings.h"

G_BEGIN_DECLS

#define LRG_TYPE_AGEING_SETTINGS_COMPONENT (lrg_ageing_settings_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgAgeingSettingsComponent, lrg_ageing_settings_component, LRG, AGEING_SETTINGS_COMPONENT, LrgComponent)

/**
 * LrgAgeingSettingsComponentClass:
 * @parent_class: the parent class
 *
 * It has a property for each name of lrg_ageing_settings_list_parts() and
 * lrg_ageing_settings_list_numbers(); below 0, which is the default, it is as in the
 * project.
 *
 * Since: 0.36
 */
struct _LrgAgeingSettingsComponentClass
{
	LrgComponentClass parent_class;

	/*< private >*/
	gpointer _reserved[4];
};

/**
 * lrg_ageing_settings_component_new:
 *
 * Returns: (transfer full): a component in which nothing is set
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettingsComponent * lrg_ageing_settings_component_new (void);

/**
 * lrg_ageing_settings_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the one that counts for all of the level; those of
 *   single things (#LrgAgeingComponent) are none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettingsComponent * lrg_ageing_settings_component_find (LrgWorld3D *world);

/**
 * lrg_ageing_settings_component_get_settings:
 * @self: an #LrgAgeingSettingsComponent
 *
 * Returns: (transfer none): its settings; what its properties do not set is as in the
 *   level, for a single thing, and in the project
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_component_get_settings (LrgAgeingSettingsComponent *self);

G_END_DECLS
