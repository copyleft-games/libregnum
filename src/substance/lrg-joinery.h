/* lrg-joinery.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgJoinery: a structure whose parts are held by nails, bolts, glue or welds in the
 * place of bonds that are as strong as the parts.  When a joint lets go the others
 * bear its load, and may follow.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../destruction/lrg-stress-solver.h"
#include "lrg-fastened.h"

G_BEGIN_DECLS

#define LRG_TYPE_JOINERY (lrg_joinery_get_type ())

/**
 * LrgJoinery:
 *
 * The joints of a structure.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgJoinery, lrg_joinery, LRG, JOINERY, GObject)

/**
 * lrg_joinery_new:
 * @solver: a structure
 *
 * Returns: (transfer full): no joints yet
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgJoinery * lrg_joinery_new (LrgStressSolver *solver);

/**
 * lrg_joinery_new_for_mesh:
 * @mesh: a prepared #LrgDestructibleMesh: a building, a crate, a fence
 *
 * What falls off it when a joint has let go falls as other pieces of it do.
 *
 * Returns: (transfer full) (nullable): no joints yet; %NULL when @mesh is not prepared
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgJoinery * lrg_joinery_new_for_mesh (LrgDestructibleMesh *mesh);

/**
 * lrg_joinery_set_joint:
 * @self: an #LrgJoinery
 * @bond: a bond of the structure
 * @joint: (nullable): what holds there from now on; %NULL: as strong as its parts, as
 *   it was
 *
 * The bond breaks when nothing of @joint is left, and not before.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_joinery_set_joint (LrgJoinery  *self,
                            guint        bond,
                            LrgFastened *joint);

/**
 * lrg_joinery_get_joint:
 * @self: an #LrgJoinery
 * @bond: a bond
 *
 * Returns: (transfer none) (nullable): what holds there, %NULL when nothing was said
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFastened * lrg_joinery_get_joint (LrgJoinery *self,
                                     guint       bond);

/**
 * lrg_joinery_join_parts:
 * @self: an #LrgJoinery of a mesh
 * @near: a part of it
 * @far: another part
 * @fastening: what holds the two
 * @near_stuff: what the near part is made of
 * @near_thickness: m of it under the heads
 * @far_stuff: what the far part is made of
 * @far_thickness: m of it to go into
 * @spacing: m from one nail to the next, or the size of a patch of glue
 *
 * Every place where pieces of the two touch is held by @fastening from now on, by as
 * many as the area takes, one at least.
 *
 * Returns: how many nails or patches there are now between the two
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joinery_join_parts (LrgJoinery     *self,
                              guint           near,
                              guint           far,
                              LrgFastening   *fastening,
                              const LrgStuff *near_stuff,
                              gdouble         near_thickness,
                              const LrgStuff *far_stuff,
                              gdouble         far_thickness,
                              gdouble         spacing);

/**
 * lrg_joinery_step:
 * @self: an #LrgJoinery
 * @seconds: how long it stands so
 *
 * Works out what each joint bears, lets go what is too weak, and works it out again
 * until nothing lets go any more.
 *
 * Returns: how many nails or patches let go
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joinery_step (LrgJoinery *self,
                        gdouble     seconds);

/**
 * lrg_joinery_get_left:
 * @self: an #LrgJoinery
 *
 * Returns: how many nails or patches hold, in all its joints
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joinery_get_left (LrgJoinery *self);

/**
 * lrg_joinery_get_load:
 * @self: an #LrgJoinery
 *
 * Returns: the share of its strength the worst of them uses
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_joinery_get_load (LrgJoinery *self);

G_END_DECLS
