/* lrg-surface-drops-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurfaceDropsComponent: drops on the mesh, skinned model, person or cloth
 * beside it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-condition-store.h"
#include "lrg-surface-drops.h"
#include "lrg-surface-drops-renderer.h"

G_BEGIN_DECLS

#define LRG_TYPE_SURFACE_DROPS_COMPONENT (lrg_surface_drops_component_get_type ())

/**
 * LrgSurfaceDropsComponent:
 *
 * `surface-drops3d` in levels: water, sweat, dew or blood on what is beside it: a
 * mesh, a skinned model, a person or cloth.  It follows its pose, takes the wind of
 * an `air-flow3d` and the steam in the air of the room, and what falls off lands on
 * the bodies of the physics and joins the liquid on the floor of a `liquid3d`.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSurfaceDropsComponent, lrg_surface_drops_component, LRG, SURFACE_DROPS_COMPONENT, LrgComponent)

/**
 * lrg_surface_drops_component_new:
 * @drops: (nullable) (transfer none): drops to draw and let move, whose pose the
 *   caller sets; %NULL: it makes some for what is beside it
 *
 * Returns: (transfer full): a new #LrgSurfaceDropsComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDropsComponent * lrg_surface_drops_component_new (LrgSurfaceDrops *drops);

/**
 * lrg_surface_drops_component_get_drops:
 * @self: an #LrgSurfaceDropsComponent
 *
 * Returns: (transfer none) (nullable): the drops, %NULL until there was a mesh
 *   beside it in an update
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDrops * lrg_surface_drops_component_get_drops (LrgSurfaceDropsComponent *self);

/**
 * lrg_surface_drops_component_get_renderer:
 * @self: an #LrgSurfaceDropsComponent
 *
 * Returns: (transfer none): what draws them
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSurfaceDropsRenderer * lrg_surface_drops_component_get_renderer (LrgSurfaceDropsComponent *self);

/**
 * lrg_surface_drops_component_set_condition:
 * @self: an #LrgSurfaceDropsComponent
 * @store: (nullable): what remembers the thing; %NULL parts them
 * @id: the number of the thing in it
 * @surface: (nullable): its shape there
 * @layer: (nullable): the layer dry matter becomes, "mud" for %NULL
 *
 * lrg_surface_drops_set_condition(), also for drops that are made later.  Without a
 * call it joins the `condition3d` beside it, and is of its material.  When
 * nobody has looked for two seconds the condition takes all of the liquid over, and
 * the thing costs nothing here; it comes back when somebody looks.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_component_set_condition (LrgSurfaceDropsComponent *self,
                                                LrgConditionStore        *store,
                                                guint32                   id,
                                                LrgConditionSurface      *surface,
                                                const gchar              *layer);

G_END_DECLS
