/* lrg-liquid-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidComponent: liquid in a level.  In a box around its entity it runs
 * over the floors of the level, through doors and what breaks, and is drawn;
 * and the bodies of the world float in it and in every #LrgWaterComponent.
 * LrgLiquidSourceComponent: where it comes from: a tap, a burst pipe, a full
 * bath, a drain.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../air/lrg-air-grid.h"
#include "../graphics/lrg-water-surface.h"
#include "lrg-buoyancy.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIQUID_COMPONENT (lrg_liquid_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidComponent, lrg_liquid_component, LRG, LIQUID_COMPONENT, LrgComponent)

/**
 * lrg_liquid_component_new:
 * @liquid: (nullable): a preset of #LrgLiquid, %NULL for water
 * @size_x: size of the box around the entity, m; 0 for no flowing liquid,
 *   only floating
 * @size_y: its height
 * @size_z: its depth
 *
 * Returns: (transfer full): a new #LrgLiquidComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidComponent * lrg_liquid_component_new (const gchar *liquid,
                                               gfloat       size_x,
                                               gfloat       size_y,
                                               gfloat       size_z);

/**
 * lrg_liquid_component_set_grid:
 * @self: an #LrgLiquidComponent
 * @grid: (nullable): a grid somebody else keeps up to date, %NULL for one of
 *   its own
 * @level: which of its cells are used
 *
 * Shares a grid with other systems.  It should leave out what moves by itself
 * (lrg_air_grid_set_skip_movers()).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_component_set_grid (LrgLiquidComponent *self,
                                    LrgAirGrid         *grid,
                                    guint               level);

/**
 * lrg_liquid_component_prepare:
 * @self: an #LrgLiquidComponent in a level
 *
 * Reads the floors now, and waits until that is done: for the loading of a
 * level, for films, and for whatever has to come out the same every time.
 * Without it the floors of a large box are read by a thread, which takes up to
 * some seconds, and liquid comes when they are there.
 *
 * Returns: %TRUE when there is a place for liquid to flow in
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_component_prepare (LrgLiquidComponent *self);

/**
 * lrg_liquid_component_get_flow:
 * @self: an #LrgLiquidComponent
 *
 * Returns: (transfer none) (nullable): the liquid; %NULL before the first
 *   update in a world, and with a size of 0
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidFlow * lrg_liquid_component_get_flow (LrgLiquidComponent *self);

/**
 * lrg_liquid_component_get_buoyancy:
 * @self: an #LrgLiquidComponent
 *
 * Returns: (transfer none) (nullable): what makes bodies float; %NULL while
 *   the world has no physics
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBuoyancy * lrg_liquid_component_get_buoyancy (LrgLiquidComponent *self);

/**
 * lrg_liquid_component_get_surface:
 * @self: an #LrgLiquidComponent
 *
 * Returns: (transfer none): what draws it, to change its look
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWaterSurface * lrg_liquid_component_get_surface (LrgLiquidComponent *self);

#define LRG_TYPE_LIQUID_SOURCE_COMPONENT (lrg_liquid_source_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidSourceComponent, lrg_liquid_source_component, LRG, LIQUID_SOURCE_COMPONENT, LrgComponent)

/**
 * lrg_liquid_source_component_new:
 * @rate: m3/s, negative for a drain, 0 for none
 * @radius: metres
 *
 * A source at the place of its entity, for the #LrgLiquidComponent whose box
 * it is in.
 *
 * Returns: (transfer full): a new #LrgLiquidSourceComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidSourceComponent * lrg_liquid_source_component_new (gfloat rate,
                                                            gfloat radius);

G_END_DECLS
