/* lrg-ageing-settings.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The constants of what years and heat do.  Whether anything of it happens, and how fast,
 * is said to LrgSubstanceParts, for a project, a level or a thing: the parts are "decay"
 * and "heat", and these constants are their settings:
 *
 *   materials: { decay: { factor: 10, rot: 0, water-splash: 6 }, heat: on }
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_AGEING_SETTINGS (lrg_ageing_settings_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAgeingSettings, lrg_ageing_settings, LRG, AGEING_SETTINGS, GObject)

/**
 * lrg_ageing_settings_new:
 * @thing: (nullable): whose they are: an #LrgEntity3D, an #LrgWorld3D or another object,
 *   for which #LrgSubstanceParts is asked; %NULL for some that belong to nobody else,
 *   above which there is only the game and the project
 *
 * Returns: (transfer full): what #LrgSubstanceParts has for @thing, now and later
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_new (GObject *thing);

/**
 * lrg_ageing_settings_get_default:
 *
 * Those of the game as a whole (lrg_substance_parts_get_default()), for all that has none
 * of its own.
 *
 * Returns: (transfer none): the default ones
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingSettings * lrg_ageing_settings_get_default (void);

/**
 * lrg_ageing_settings_set:
 * @self: an #LrgAgeingSettings
 * @name: a constant (lrg_substance_part_list_settings() of "decay" and "heat" has them
 *   all), the name of a law, or "decay" or "heat"
 * @value: the constant in SI units; for a law how much faster it is than the others, 0
 *   for never; for a part its factor, 0 switches it off; %NAN is ignored
 *
 * Says it to the #LrgSubstanceParts of the thing.  What has happened until now stays:
 * things that know time are to be looked at first (lrg_ageing_look()), or the time since
 * then goes by the new settings.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_settings_set (LrgAgeingSettings *self,
                              const gchar       *name,
                              gdouble            value);

/**
 * lrg_ageing_settings_unset:
 * @self: an #LrgAgeingSettings
 * @name: as for lrg_ageing_settings_set()
 *
 * From now on it is as those above the thing say.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_settings_unset (LrgAgeingSettings *self,
                                const gchar       *name);

/**
 * lrg_ageing_settings_get:
 * @self: an #LrgAgeingSettings
 * @name: as for lrg_ageing_settings_set()
 *
 * Returns: what counts; for "decay" and "heat" the factor, or 0 while it is off
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ageing_settings_get (LrgAgeingSettings *self,
                                 const gchar       *name);

G_END_DECLS
