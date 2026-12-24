/* lrg-air-charge-component.h - an explosive in a level
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../ecs/lrg-component.h"
#include "../lrg-version.h"
#include "lrg-air-grid.h"
#include "lrg-blast.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_CHARGE_COMPONENT (lrg_air_charge_component_get_type ())

/**
 * LrgAirChargeComponent:
 *
 * `air-charge3d` in levels.  Its entity is an explosive: after a fuse, or
 * when lrg_air_charge_component_detonate() says so, it goes off once.  The
 * wave of an #LrgBlastField then runs through the level: bodies are pushed,
 * panes and walls break when it gets to them, walls shield, and the
 * #LrgAirSoundBus of the level gets the sound.  There is a flash for as long
 * as a fireball burns.
 *
 * The entity is hidden when it goes off.  Remove it, if at all, when
 * lrg_air_charge_component_get_field() is %NULL again: the wave runs with it.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirChargeComponent, lrg_air_charge_component, LRG, AIR_CHARGE_COMPONENT, LrgComponent)

/**
 * lrg_air_charge_component_new:
 * @mass: in kg
 * @explosive: (nullable): a name lrg_blast_get_equivalence() knows, or %NULL
 *   for TNT
 *
 * Returns: (transfer full): a new #LrgAirChargeComponent without a fuse
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirChargeComponent * lrg_air_charge_component_new (gdouble      mass,
                                                      const gchar *explosive);

/**
 * lrg_air_charge_component_detonate:
 * @self: an #LrgAirChargeComponent
 * @delay: seconds from now
 *
 * Sets it off, at the next fixed step at the earliest.
 *
 * Returns: %FALSE when it has gone off already
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_charge_component_detonate (LrgAirChargeComponent *self,
                                            gdouble                delay);

/**
 * lrg_air_charge_component_set_snapshot:
 * @self: an #LrgAirChargeComponent
 * @snapshot: (nullable): the place, from a grid the game keeps up to date
 *
 * Uses the game's own picture of what is solid.  Without one the component
 * makes a grid of what is within #LrgAirChargeComponent:walls metres.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_charge_component_set_snapshot (LrgAirChargeComponent *self,
                                            LrgAirSnapshot        *snapshot);

/**
 * lrg_air_charge_component_get_field:
 * @self: an #LrgAirChargeComponent
 *
 * For whatever wants to know the pressure somewhere.
 *
 * Returns: (transfer none) (nullable): the wave while it runs, or %NULL
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgBlastField * lrg_air_charge_component_get_field (LrgAirChargeComponent *self);

G_END_DECLS
