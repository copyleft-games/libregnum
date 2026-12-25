/* lrg-hull-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullComponent: an #LrgHull made from the things of a level: rooms and walls
 * are entities under its own.  It is seen, heard and saved.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-hull.h"

G_BEGIN_DECLS

/**
 * LrgHullRoomKind:
 * @LRG_HULL_ROOM_CABIN: a place for people
 * @LRG_HULL_ROOM_TANK: a ballast or trim tank
 * @LRG_HULL_ROOM_BOTTLE: compressed air, for all tanks of the hull
 *
 * What an #LrgHullRoomComponent is for.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_HULL_ROOM_CABIN,
	LRG_HULL_ROOM_TANK,
	LRG_HULL_ROOM_BOTTLE
} LrgHullRoomKind;

LRG_AVAILABLE_IN_ALL
GType lrg_hull_room_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_HULL_ROOM_KIND (lrg_hull_room_kind_get_type ())

#define LRG_TYPE_HULL_COMPONENT (lrg_hull_component_get_type ())

/**
 * LrgHullComponent:
 *
 * A ship or a house under water (hull3d).  The entities below its own that
 * have an #LrgHullRoomComponent are its rooms, those with an
 * #LrgHullPartComponent its walls, windows and hatches.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHullComponent, lrg_hull_component, LRG, HULL_COMPONENT, LrgComponent)

#define LRG_TYPE_HULL_ROOM_COMPONENT (lrg_hull_room_component_get_type ())

/**
 * LrgHullRoomComponent:
 *
 * A room, a tank or a bottle of a hull (hull-room3d), with its valves and pump.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHullRoomComponent, lrg_hull_room_component, LRG, HULL_ROOM_COMPONENT, LrgComponent)

#define LRG_TYPE_HULL_PART_COMPONENT (lrg_hull_part_component_get_type ())

/**
 * LrgHullPartComponent:
 *
 * A wall, window or hatch of a hull (hull-part3d).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHullPartComponent, lrg_hull_part_component, LRG, HULL_PART_COMPONENT, LrgComponent)

/**
 * lrg_hull_component_new:
 *
 * Returns: (transfer full): a new #LrgHullComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullComponent * lrg_hull_component_new (void);

/**
 * lrg_hull_component_find:
 * @world: a level
 * @point: (array fixed-size=3) (nullable): a place, or %NULL for the first there
 *   is
 *
 * Returns: (transfer none) (nullable): the hull of which @point is in a room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullComponent * lrg_hull_component_find (LrgWorld3D   *world,
                                            const gfloat *point);

/**
 * lrg_hull_component_prepare:
 * @self: an #LrgHullComponent in a level
 *
 * Makes the hull from the entities now, not in the first step.
 *
 * Returns: whether it has a room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_component_prepare (LrgHullComponent *self);

/**
 * lrg_hull_component_rebuild:
 * @self: an #LrgHullComponent
 *
 * Makes it anew in the next step: something was added, taken away or moved.  What
 * is still there under the same name keeps its water and its holes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_hull_component_rebuild (LrgHullComponent *self);

/**
 * lrg_hull_component_get_hull:
 * @self: an #LrgHullComponent
 *
 * Returns: (transfer none) (nullable): what it works with; %NULL before it was
 *   made
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHull * lrg_hull_component_get_hull (LrgHullComponent *self);

/**
 * lrg_hull_component_get_passage:
 * @self: an #LrgHullComponent
 * @from: (array fixed-size=3): where a sound is, in the world
 * @to: (array fixed-size=3): where it is heard
 * @out_gains: (out caller-allocates) (array fixed-size=8): pressure there for
 *   1 Pa that would arrive without the hull, for the octaves from 63 Hz on
 *
 * What the skin of the hull does to a sound that goes in, out or through
 * bulkheads.
 *
 * Returns: %FALSE when nothing of the hull is between them (all gains are 1)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_component_get_passage (LrgHullComponent *self,
                                         const gfloat     *from,
                                         const gfloat     *to,
                                         gfloat           *out_gains);

/**
 * lrg_hull_component_move_point:
 * @self: an #LrgHullComponent
 * @point: (array fixed-size=3): a place on or near a wall, in the space of the
 *   hull, as it is without pressure
 * @out: (out caller-allocates) (array fixed-size=3): where it is now
 *
 * For what is fastened to a wall.  It goes as far as the wall is drawn to go
 * (#LrgHullComponent:strain-scale).
 *
 * Returns: %FALSE when no wall is within half a metre, and @out is @point
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_component_move_point (LrgHullComponent *self,
                                        const gfloat     *point,
                                        gfloat           *out);

/**
 * lrg_hull_component_make_state:
 * @self: an #LrgHullComponent
 *
 * Water, air, holes, doors, valves and pumps, for a saved game or another
 * machine.  #LrgAirComponent and #LrgAirNet do it for all hulls of a level.
 *
 * Returns: (transfer full) (nullable): bytes, %NULL before it was made
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_hull_component_make_state (LrgHullComponent *self);

/**
 * lrg_hull_component_apply_state:
 * @self: an #LrgHullComponent
 * @state: what lrg_hull_component_make_state() gave
 *
 * Returns: %FALSE for a state of another hull or one that is damaged; nothing
 *   changes then.  A hull that is in no level yet takes @state when it is made, and
 *   %TRUE says nothing about it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_component_apply_state (LrgHullComponent *self,
                                         GBytes           *state);

/**
 * lrg_hull_room_component_new:
 * @kind: what it is for
 *
 * Returns: (transfer full): a box of 2 m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullRoomComponent * lrg_hull_room_component_new (LrgHullRoomKind kind);

/**
 * lrg_hull_room_component_get_state:
 * @self: an #LrgHullRoomComponent
 * @out: (out caller-allocates): how the room is
 *
 * Returns: %FALSE when it is in no hull
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_room_component_get_state (LrgHullRoomComponent *self,
                                            LrgHullRoomState     *out);

/**
 * lrg_hull_room_component_get_number:
 * @self: an #LrgHullRoomComponent
 *
 * Returns: its number in the #LrgHull, 0 for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_room_component_get_number (LrgHullRoomComponent *self);

/**
 * lrg_hull_part_component_new:
 * @shape: its shape
 *
 * Returns: (transfer full): a new #LrgHullPartComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHullPartComponent * lrg_hull_part_component_new (LrgHullShape shape);

/**
 * lrg_hull_part_component_get_state:
 * @self: an #LrgHullPartComponent
 * @out: (out caller-allocates): how the wall is
 *
 * Returns: %FALSE when it is in no hull
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_hull_part_component_get_state (LrgHullPartComponent *self,
                                            LrgHullPartState     *out);

/**
 * lrg_hull_part_component_get_number:
 * @self: an #LrgHullPartComponent
 *
 * Returns: its number in the #LrgHull, 0 for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_hull_part_component_get_number (LrgHullPartComponent *self);

G_END_DECLS
