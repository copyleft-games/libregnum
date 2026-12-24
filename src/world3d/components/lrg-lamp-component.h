/* lrg-lamp-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLampComponent: one switch, one colour and one brightness for what
 * glows and what it lights.  It sits on an entity and rules the
 * #LrgLightComponent<!-- -->s and the glowing materials on it and below it: a
 * headlight with its bulb and beam, a street lamp, a window with somebody at
 * home.  It can switch itself on when it gets dark.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../lrg-types.h"
#include "../../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_LAMP_COMPONENT (lrg_lamp_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLampComponent, lrg_lamp_component, LRG, LAMP_COMPONENT, LrgComponent)

/**
 * lrg_lamp_component_new:
 *
 * Creates a lamp that is on, white, at the brightness its lights and
 * materials have by themselves.
 *
 * Returns: (transfer full): a new #LrgLampComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLampComponent * lrg_lamp_component_new (void);

/**
 * lrg_lamp_component_set_on:
 * @self: an #LrgLampComponent
 * @on: whether it is switched on
 *
 * Sets #LrgLampComponent:on.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_lamp_component_set_on (LrgLampComponent *self,
                                gboolean          on);

/**
 * lrg_lamp_component_get_on:
 * @self: an #LrgLampComponent
 *
 * Returns: #LrgLampComponent:on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_lamp_component_get_on (LrgLampComponent *self);

/**
 * lrg_lamp_component_get_level:
 * @self: an #LrgLampComponent
 *
 * How bright it is at this moment: between 0 and 1 while it is switched on or
 * off (#LrgLampComponent:fade), with #LrgLampComponent:automatic by the
 * light of the day.
 *
 * Returns: 0 (dark) .. 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_lamp_component_get_level (LrgLampComponent *self);

/**
 * lrg_lamp_component_refresh:
 * @self: an #LrgLampComponent
 *
 * Looks again for the lights and materials it rules.  Needed after some were
 * added below its entity, or given another material, while the world runs.
 * What it ruled gets back its own light first, as it does when the lamp is
 * removed; a fade goes on.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_lamp_component_refresh (LrgLampComponent *self);

G_END_DECLS
