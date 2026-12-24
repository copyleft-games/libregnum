/* lrg-landscape-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLandscapeComponent - draws the land of a `.landscape.yaml` file around
 * its entity: the ground to the horizon, grass at the feet, and tens of
 * thousands of trees.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "../lrg-types.h"
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_LANDSCAPE_COMPONENT (lrg_landscape_component_get_type ())

/**
 * LrgLandscapeComponent:
 *
 * A component (`landscape3d` in levels) that draws a landscape.  Of its
 * entity only the position counts.  Without a window it draws nothing, but
 * lrg_landscape_component_height_at() works.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLandscapeComponent, lrg_landscape_component, LRG, LANDSCAPE_COMPONENT, LrgComponent)

/**
 * lrg_landscape_component_new:
 * @path: (nullable): a `.landscape.yaml` file
 *
 * Returns: (transfer full): a new #LrgLandscapeComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLandscapeComponent * lrg_landscape_component_new (const gchar *path);

/**
 * lrg_landscape_component_height_at:
 * @self: an #LrgLandscapeComponent
 * @x: a place in the world
 * @z: a place in the world
 * @out_y: (out): the height of the ground there
 *
 * The ground as it is drawn: roads, yards and stream beds, but no plants.
 *
 * Returns: %FALSE outside of the land, or without one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_landscape_component_height_at (LrgLandscapeComponent *self,
                                            gfloat                 x,
                                            gfloat                 z,
                                            gfloat                *out_y);

/**
 * lrg_landscape_component_get_n_plants:
 * @self: an #LrgLandscapeComponent
 *
 * Returns: how many trees, bushes and stones stand on the land
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_landscape_component_get_n_plants (LrgLandscapeComponent *self);

/**
 * lrg_landscape_component_get_drawn:
 * @self: an #LrgLandscapeComponent
 * @out_near: (out) (optional): plants drawn as meshes in the last picture
 * @out_far: (out) (optional): plants drawn as impostors
 * @out_triangles: (out) (optional): triangles of the ground, the grass and the
 *   plants, without shadows
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_landscape_component_get_drawn (LrgLandscapeComponent *self,
                                        guint                 *out_near,
                                        guint                 *out_far,
                                        guint                 *out_triangles);

G_END_DECLS
