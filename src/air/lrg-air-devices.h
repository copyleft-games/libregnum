/* lrg-air-devices.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What moves, holds and gives off gas in a level: fans and vents, tanks and
 * bottles, leaks, burners and heaters.  Each is a component that works on the
 * LrgAirFlow of its level and does nothing in a level without one.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-air-gas.h"

G_BEGIN_DECLS

/**
 * LrgAirVentKind:
 * @LRG_AIR_VENT_FAN: stands in a room and stirs its air
 * @LRG_AIR_VENT_SUPPLY: blows air from outside into the room before it
 * @LRG_AIR_VENT_EXHAUST: takes air from the room before it to the outside
 * @LRG_AIR_VENT_THROUGH: takes air from the room behind it to the one before
 *   it: a fan in a wall
 *
 * What a vent joins.
 *
 * Since: 0.35
 */
typedef enum
{
	LRG_AIR_VENT_FAN,
	LRG_AIR_VENT_SUPPLY,
	LRG_AIR_VENT_EXHAUST,
	LRG_AIR_VENT_THROUGH
} LrgAirVentKind;

LRG_AVAILABLE_IN_ALL
GType lrg_air_vent_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_VENT_KIND (lrg_air_vent_kind_get_type ())

#define LRG_TYPE_AIR_VENT_COMPONENT (lrg_air_vent_component_get_type ())

/**
 * LrgAirVentComponent:
 *
 * A fan or a vent (`air-vent3d` in levels).  It blows along the forward (-z) of
 * its entity, which stands at the grille.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirVentComponent, lrg_air_vent_component, LRG, AIR_VENT_COMPONENT, LrgComponent)

/**
 * lrg_air_vent_component_new:
 * @kind: what it joins
 * @flow: m3/s with nothing against it
 *
 * Returns: (transfer full): a new #LrgAirVentComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirVentComponent * lrg_air_vent_component_new (LrgAirVentKind kind,
                                                  gfloat         flow);

#define LRG_TYPE_AIR_TANK_COMPONENT (lrg_air_tank_component_get_type ())

/**
 * LrgAirTankComponent:
 *
 * A tank or a bottle (`air-tank3d` in levels) that empties into the room it
 * stands in while #LrgAirTankComponent:open is on.  What it holds is a gas all
 * the way: propane that boils out of its liquid is not in it.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirTankComponent, lrg_air_tank_component, LRG, AIR_TANK_COMPONENT, LrgComponent)

/**
 * lrg_air_tank_component_new:
 * @gas: (nullable): the nick of an #LrgAirSpecies, or `air`, which %NULL is too
 * @volume: m3
 * @pressure: absolute, in pascal
 *
 * Returns: (transfer full): a new #LrgAirTankComponent, closed
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirTankComponent * lrg_air_tank_component_new (const gchar *gas,
                                                  gfloat       volume,
                                                  gfloat       pressure);

/**
 * lrg_air_tank_component_get_content:
 * @self: an #LrgAirTankComponent
 * @out_air: (out caller-allocates): what is in it now
 *
 * Reads the tank.
 *
 * Returns: kg/s that leave it
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_tank_component_get_content (LrgAirTankComponent *self,
                                            LrgAirSample        *out_air);

#define LRG_TYPE_AIR_SOURCE_COMPONENT (lrg_air_source_component_get_type ())

/**
 * LrgAirSourceComponent:
 *
 * Something that gives gas or heat to the room it is in, all the time
 * (`air-source3d` in levels): a pipe that leaks, a burner, a heater, people who
 * breathe.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSourceComponent, lrg_air_source_component, LRG, AIR_SOURCE_COMPONENT, LrgComponent)

/**
 * lrg_air_source_component_new:
 * @species: what comes out
 * @rate: kg/s
 * @watts: heat that it gives off besides
 *
 * Returns: (transfer full): a new #LrgAirSourceComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSourceComponent * lrg_air_source_component_new (LrgAirSpecies species,
                                                      gfloat        rate,
                                                      gfloat        watts);

G_END_DECLS
