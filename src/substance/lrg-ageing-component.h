/* lrg-ageing-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `ageing3d`: a thing in a level that grows old and is heated.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-ageing.h"
#include "lrg-ageing-settings-component.h"
#include "lrg-heating.h"

G_BEGIN_DECLS

#define LRG_TYPE_AGEING_COMPONENT (lrg_ageing_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAgeingComponent, lrg_ageing_component, LRG, AGEING_COMPONENT, LrgAgeingSettingsComponent)

/**
 * lrg_ageing_component_new:
 *
 * `ageing3d`: a thing of "material" and "thickness" that has been in "climate" for "years"
 * and gets older by "years-per-second".  It has all settings of
 * #LrgAgeingSettingsComponent, for itself alone; as long as neither they nor the level nor
 * the project switch something on it does nothing.  With "tints" what is drawn beside it
 * takes the colour of its rust, patina, fading or char.
 *
 * Returns: (transfer full): a component of steel, 5 mm
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeingComponent * lrg_ageing_component_new (void);

/**
 * lrg_ageing_component_get_ageing:
 * @self: an #LrgAgeingComponent
 *
 * Returns: (transfer none) (nullable): the thing as it ages, up to date to the day; %NULL
 *   while all that goes by years is off, or its material does not exist
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeing * lrg_ageing_component_get_ageing (LrgAgeingComponent *self);

/**
 * lrg_ageing_component_get_heating:
 * @self: an #LrgAgeingComponent
 *
 * What heats it is set there (lrg_heating_set_face(), lrg_heating_join_fire()); it stands
 * in the air of its room when the level has an `air-flow3d` and "heat-to-air" is on.
 *
 * Returns: (transfer none) (nullable): the thing as it is heated; %NULL while "heat" is off
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHeating * lrg_ageing_component_get_heating (LrgAgeingComponent *self);

G_END_DECLS
