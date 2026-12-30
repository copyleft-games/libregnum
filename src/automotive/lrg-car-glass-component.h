/* lrg-car-glass-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * car-glass3d: what is on a pane, drawn over its glass, and the arms that wipe it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-glass-pane.h"

G_BEGIN_DECLS

/**
 * LrgGlassPlace:
 * @LRG_GLASS_PLACE_OWN: a window of its own, of a house or of a shop: the component works it out
 * @LRG_GLASS_PLACE_WINDSCREEN: the windscreen of the vehicle that the entity belongs to
 * @LRG_GLASS_PLACE_REAR: its rear window
 * @LRG_GLASS_PLACE_LEFT: the windows on its left
 * @LRG_GLASS_PLACE_RIGHT: the windows on its right
 *
 * Which pane an #LrgCarGlassComponent shows.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GLASS_PLACE_OWN,
	LRG_GLASS_PLACE_WINDSCREEN,
	LRG_GLASS_PLACE_REAR,
	LRG_GLASS_PLACE_LEFT,
	LRG_GLASS_PLACE_RIGHT
} LrgGlassPlace;

#define LRG_TYPE_GLASS_PLACE (lrg_glass_place_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_glass_place_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_CAR_GLASS_COMPONENT (lrg_car_glass_component_get_type ())

/**
 * LrgCarGlassComponent:
 *
 * Belongs on the entity that draws a pane. It draws fog, frost, ice, snow, dirt and drops
 * over that glass, from both sides, and turns the wiper arms that #LrgCarGlassComponent:wipers
 * names. On a vehicle the #LrgCarGlass of its motor-vehicle3d says what is there; while that is
 * switched off the pane is clear and the arms move all the same. With
 * %LRG_GLASS_PLACE_OWN it needs no vehicle: it has a #LrgGlassPane of its own in the weather
 * of the level.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarGlassComponent, lrg_car_glass_component, LRG, CAR_GLASS_COMPONENT, LrgComponent)

/**
 * lrg_car_glass_component_new:
 *
 * Returns: (transfer full): a new #LrgCarGlassComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarGlassComponent * lrg_car_glass_component_new (void);

/**
 * lrg_car_glass_component_get_pane:
 * @self: an #LrgCarGlassComponent
 *
 * What is on it, to scrape it or to breathe on it. One of a vehicle is there after its first
 * step, and shared by all windows of a side.
 *
 * Returns: (transfer none) (nullable): the pane, or %NULL while glass is switched off or the
 *   vehicle has no such pane
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGlassPane * lrg_car_glass_component_get_pane (LrgCarGlassComponent *self);

/**
 * lrg_car_glass_component_find_point:
 * @self: an #LrgCarGlassComponent
 * @point: (array fixed-size=3): in the world, such as where a ray hit the pane
 * @x: (out) (optional): m to the right of the middle, seen from inside
 * @y: (out) (optional): m up from its lower edge
 *
 * Where a point of the world is on the pane, for lrg_glass_pane_scrape() and its like.
 *
 * Returns: whether it is on the pane; %FALSE without a mesh
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_glass_component_find_point (LrgCarGlassComponent *self,
                                             const gfloat         *point,
                                             gdouble              *x,
                                             gdouble              *y);

/**
 * lrg_car_glass_component_get_point:
 * @self: an #LrgCarGlassComponent
 * @x: m to the right of the middle, seen from inside
 * @y: m up from its lower edge
 * @point: (out caller-allocates) (array fixed-size=3): in the world
 *
 * The other way round. Of a pane that is bent it is on the flat one through its middle.
 *
 * Returns: %FALSE without a mesh
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_glass_component_get_point (LrgCarGlassComponent *self,
                                            gdouble               x,
                                            gdouble               y,
                                            gfloat               *point);

/**
 * lrg_car_glass_component_get_wiper_angle:
 * @self: an #LrgCarGlassComponent
 * @arm: 0 for the first name in #LrgCarGlassComponent:wipers
 *
 * Returns: rad that this arm has turned from where it parks, against the clock seen from
 *   inside; 0 without one
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_glass_component_get_wiper_angle (LrgCarGlassComponent *self,
                                                 guint                 arm);

G_END_DECLS
