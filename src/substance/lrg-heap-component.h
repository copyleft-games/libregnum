/* lrg-heap-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHeapComponent (`heap3d`): sand, soil or snow in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-heap.h"

G_BEGIN_DECLS

#define LRG_TYPE_HEAP_COMPONENT (lrg_heap_component_get_type ())

/**
 * LrgHeapComponent:
 *
 * `heap3d` in levels: an #LrgHeap on the floor its entity is at.  Bodies lie on it, sink
 * in by their weight and leave prints; a mesh renderer beside it shows it.  It does
 * nothing until the part "change" is switched on (#LrgSubstanceParts).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHeapComponent, lrg_heap_component, LRG, HEAP_COMPONENT, LrgComponent)

/**
 * lrg_heap_component_new:
 * @material: (nullable): what it is, "sand"
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHeapComponent * lrg_heap_component_new (const gchar *material);

/**
 * lrg_heap_component_get_heap:
 * @self: an #LrgHeapComponent
 *
 * Returns: (transfer none) (nullable): the heap, %NULL until the level runs with it on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHeap * lrg_heap_component_get_heap (LrgHeapComponent *self);

/**
 * lrg_heap_component_pour:
 * @self: an #LrgHeapComponent
 * @position: (array fixed-size=3): where, in the level
 * @radius: m of the place it falls on
 * @mass: kg; below 0: taken away
 *
 * Returns: kg that came, or went (below 0)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_component_pour (LrgHeapComponent *self,
                                 const gfloat     *position,
                                 gdouble           radius,
                                 gdouble           mass);

/**
 * lrg_heap_component_tread:
 * @self: an #LrgHeapComponent
 * @position: (array fixed-size=3): the middle of the sole, in the level
 * @heading: radians about y it points to, 0 along x
 * @length: m
 * @width: m
 * @force: N
 *
 * A step of somebody who is no body of the physics: a character that is held up.
 *
 * Returns: m the foot sank in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_heap_component_tread (LrgHeapComponent *self,
                                  const gfloat     *position,
                                  gdouble           heading,
                                  gdouble           length,
                                  gdouble           width,
                                  gdouble           force);

G_END_DECLS
