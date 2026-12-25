/* lrg-shelf-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgShelfComponent ("shelf3d"): a board that bends under what stands on it, and breaks
 * under too much: a shelf, a plank, a table top, a floor board, a branch.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgShelfEnds:
 * @LRG_SHELF_ENDS_LIE: both ends lie on something: brackets, pegs, two stones
 * @LRG_SHELF_ENDS_HELD: both ends are held so that they cannot turn: let into a wall
 * @LRG_SHELF_ENDS_ONE: only the end at the low side of its axis is held, the other is
 *   free: a diving board, a branch
 *
 * What holds a board.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_SHELF_ENDS_LIE,
	LRG_SHELF_ENDS_HELD,
	LRG_SHELF_ENDS_ONE
} LrgShelfEnds;

LRG_AVAILABLE_IN_ALL
GType lrg_shelf_ends_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SHELF_ENDS (lrg_shelf_ends_get_type ())

#define LRG_TYPE_SHELF_COMPONENT (lrg_shelf_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShelfComponent, lrg_shelf_component, LRG, SHELF_COMPONENT, LrgComponent)

/**
 * lrg_shelf_component_new:
 *
 * It belongs on an entity with a static or kinematic #LrgRigidBodyComponent, one box
 * as its #LrgColliderComponent3D and an #LrgWeightComponent that says what it is made
 * of, and does something while weight is on for that.  The longer of its level sides is
 * the one that spans.
 *
 * Returns: (transfer full): a new #LrgShelfComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShelfComponent * lrg_shelf_component_new (void);

/**
 * lrg_shelf_component_get_load:
 * @self: an #LrgShelfComponent
 *
 * Returns: what stands on it, kg, without itself
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shelf_component_get_load (LrgShelfComponent *self);

/**
 * lrg_shelf_component_get_sag:
 * @self: an #LrgShelfComponent
 *
 * Returns: how far its lowest place hangs below where it was, m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shelf_component_get_sag (LrgShelfComponent *self);

/**
 * lrg_shelf_component_get_strain:
 * @self: an #LrgShelfComponent
 *
 * Returns: its stress where that is worst, by what its material bears: it breaks at 1;
 *   0 when its strength is not known
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_shelf_component_get_strain (LrgShelfComponent *self);

/**
 * lrg_shelf_component_is_broken:
 * @self: an #LrgShelfComponent
 *
 * Returns: whether it broke
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shelf_component_is_broken (LrgShelfComponent *self);

/**
 * lrg_shelf_component_break:
 * @self: an #LrgShelfComponent in a world
 * @where: 0 at one end, 1 at the other
 *
 * Breaks it there: an #LrgDestructibleComponent beside it falls to its pieces, a board
 * without one becomes two, which weigh their share.  Emits #LrgShelfComponent::broke.
 *
 * Returns: %FALSE when it is broken already or not in a world
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shelf_component_break (LrgShelfComponent *self,
                                    gdouble            where);

/**
 * lrg_shelf_component_restore:
 * @self: an #LrgShelfComponent
 *
 * It is whole again and its two halves are gone.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_shelf_component_restore (LrgShelfComponent *self);

G_END_DECLS
