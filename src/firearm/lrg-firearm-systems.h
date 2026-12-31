/* lrg-firearm-systems.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The systems of a firearm that can be switched each by itself, and lists of them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../substance/lrg-substance-parts.h"

G_BEGIN_DECLS

/**
 * LrgFirearmPreset:
 * @LRG_FIREARM_PRESET_UNSAID: what the level and the project say
 * @LRG_FIREARM_PRESET_SIMPLE: none of them: straight, clean, cold and still
 * @LRG_FIREARM_PRESET_STANDARD: bullets that fall and guns that kick, and neither heat nor dirt
 * @LRG_FIREARM_PRESET_FULL: all of them
 *
 * Lists of systems.
 *
 * Since: 0.52
 */
typedef enum
{
	LRG_FIREARM_PRESET_UNSAID,
	LRG_FIREARM_PRESET_SIMPLE,
	LRG_FIREARM_PRESET_STANDARD,
	LRG_FIREARM_PRESET_FULL
} LrgFirearmPreset;

LRG_AVAILABLE_IN_ALL
GType lrg_firearm_preset_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FIREARM_PRESET (lrg_firearm_preset_get_type ())

/**
 * lrg_firearm_system_list:
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all systems
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_firearm_system_list (void);

/**
 * lrg_firearm_preset_has:
 * @preset: a list
 * @system: the name of a system
 *
 * Returns: what @preset says about it
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceSwitch lrg_firearm_preset_has (LrgFirearmPreset  preset,
                                           const gchar      *system);

/**
 * lrg_firearm_preset_apply:
 * @preset: a list
 * @parts: the switches of a level, a thing or everything
 *
 * Sets all systems of firearms at once.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_preset_apply (LrgFirearmPreset   preset,
                               LrgSubstanceParts *parts);

/**
 * lrg_firearm_system_is_on:
 * @thing: (nullable): the entity of a gun, or of who holds it
 * @preset: what its component says
 * @system: the name of a system
 *
 * The switches of the thing itself come first, then @preset, then what is around it: the
 * level, the project.  Nobody says anything: off.
 *
 * Returns: whether it is on
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_firearm_system_is_on (GObject          *thing,
                                   LrgFirearmPreset  preset,
                                   const gchar      *system);

G_END_DECLS
