/* lrg-walker-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `walker3d`: feet for somebody in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-effort.h"
#include "lrg-footstep-sound.h"
#include "lrg-stride.h"

G_BEGIN_DECLS

/**
 * LRG_FOOT_SYSTEM_FOOTING:
 *
 * The switch of feet that are planted, slip and sink.  It is on where somebody has a
 * `walker3d` and nobody says otherwise; off, the animation walks as if there were none.
 *
 * Since: 0.51
 */
#define LRG_FOOT_SYSTEM_FOOTING "footing"

/**
 * LRG_FOOT_SYSTEM_FOOTSTEPS:
 *
 * The switch of steps that sound by sole, ground and force.  It is on where somebody has a
 * `walker3d` and nobody says otherwise, and is heard where the level has an `air-sound3d`.
 *
 * Since: 0.51
 */
#define LRG_FOOT_SYSTEM_FOOTSTEPS "footsteps"

/**
 * LRG_FOOT_SYSTEM_EFFORT:
 *
 * The switch of people who get tired.  Off until somebody says so: then nobody ever is, and
 * lrg_walker_component_get_speed() only knows what the ground gives.
 *
 * Since: 0.51
 */
#define LRG_FOOT_SYSTEM_EFFORT "effort"

typedef struct _LrgSoleMark LrgSoleMark;

/**
 * LrgSoleMark:
 * @side: 0 left, 1 right
 * @at: (array fixed-size=3): m, the middle of the sole
 * @normal: (array fixed-size=3): of the floor
 * @turn: radians about the upright, 0 looks along +X
 * @length: m of the sole
 * @width: m of it
 * @mud: 0 to 1, how much mud there is
 * @water: 0 to 1, how wet it still is
 * @color: (array fixed-size=3): red, green and blue of the mud, 0 to 1
 * @time: s of the level when it was made
 *
 * What a dirty or wet sole has left on a hard floor.
 *
 * Since: 0.51
 */
struct _LrgSoleMark
{
	guint   side;
	gdouble at[3];
	gdouble normal[3];
	gdouble turn;
	gdouble length;
	gdouble width;
	gdouble mud;
	gdouble water;
	gdouble color[3];
	gdouble time;
};

#define LRG_TYPE_WALKER_COMPONENT (lrg_walker_component_get_type ())

/**
 * LrgWalkerComponent:
 *
 * Feet for the entity it is on.  Whoever moves the entity goes on doing so; this puts an
 * #LrgStride under it, tells that what the level has underfoot, and gives the legs of a
 * `person3d` beside it to those feet.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWalkerComponent, lrg_walker_component, LRG, WALKER_COMPONENT, LrgComponent)

/**
 * lrg_walker_component_new:
 *
 * Returns: (transfer full): a new #LrgWalkerComponent
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgWalkerComponent * lrg_walker_component_new (void);

/**
 * lrg_walker_component_get_stride:
 * @self: an #LrgWalkerComponent
 *
 * Returns: (transfer none) (nullable): its feet, once it is in a level and has made a step
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgStride * lrg_walker_component_get_stride (LrgWalkerComponent *self);

/**
 * lrg_walker_component_get_up:
 * @self: an #LrgWalkerComponent
 *
 * After a fall: both feet are under the body again.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_walker_component_get_up (LrgWalkerComponent *self);

/**
 * lrg_walker_component_get_step:
 * @self: an #LrgWalkerComponent
 * @out: (out caller-allocates): the last step that was taken, as it sounds
 *
 * Within a handler of #LrgWalkerComponent::stepped it is that step: for a game that plays
 * sounds of its own.
 *
 * Returns: %FALSE before the first step
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_walker_component_get_step (LrgWalkerComponent *self,
                                        LrgFootstep        *out);

/**
 * lrg_walker_component_get_speed:
 * @self: an #LrgWalkerComponent
 * @wanted: m/s that somebody would like to go
 *
 * What comes of it here and now: feet that sink or slip give less back, and who is tired or
 * climbs with a load cannot go as fast (with the switch %LRG_FOOT_SYSTEM_EFFORT on).  Move
 * the entity at that speed.
 *
 * Returns: m/s, at most @wanted
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_walker_component_get_speed (LrgWalkerComponent *self,
                                        gdouble             wanted);

/**
 * lrg_walker_component_get_n_marks:
 * @self: an #LrgWalkerComponent
 *
 * Returns: how many marks their soles have left on hard floors that are still there
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
guint lrg_walker_component_get_n_marks (LrgWalkerComponent *self);

/**
 * lrg_walker_component_get_mark:
 * @self: an #LrgWalkerComponent
 * @index: from the oldest on
 * @out: (out caller-allocates): the mark
 *
 * Returns: %FALSE when there are not so many
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_walker_component_get_mark (LrgWalkerComponent *self,
                                        guint               index,
                                        LrgSoleMark        *out);

/**
 * lrg_walker_component_get_effort:
 * @self: an #LrgWalkerComponent
 *
 * Returns: (transfer none) (nullable): how tired they are, %NULL while nobody asked for that
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgEffort * lrg_walker_component_get_effort (LrgWalkerComponent *self);

G_END_DECLS
