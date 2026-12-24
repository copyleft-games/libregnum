/* lrg-hull-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../liquid/lrg-liquid-component-private.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-hull-component.h"
#include "lrg-hull-private.h"

G_BEGIN_DECLS

typedef struct
{
	LrgHullRoomKind  kind;
	LrgPhysicsShape *shape;            /* NULL for a bottle */
	gdouble          volume;           /* of a bottle */
	gdouble          pressure;
	gdouble          temperature;
	gdouble          water;
	gdouble          port;             /* m2 */
	gdouble          vent;
	gdouble          valve;
	gdouble          pump_rate;
	gdouble          pump_pressure;
	gdouble          flood;            /* the controls */
	gdouble          blow;
	gdouble          pump;
} HullRoomPlan;

typedef struct
{
	LrgHullWall wall;
	gboolean    own_thickness;
	gboolean    own_ribs;
	gboolean    own_material;
	gdouble     holds;
	gdouble     open;
	gboolean    broken;
	const gchar *from;
	const gchar *to;
} HullPartPlan;

/* What the entities say.  FALSE for one that is nothing. */
G_GNUC_INTERNAL gboolean _lrg_hull_room_component_plan   (LrgHullRoomComponent *self,
                                                          HullRoomPlan         *out);
G_GNUC_INTERNAL gboolean _lrg_hull_part_component_plan   (LrgHullPartComponent *self,
                                                          HullPartPlan         *out);
/* Where it is in the hull now, without scale, and the axis that goes through a
 * flat wall made its z. */
G_GNUC_INTERNAL gboolean _lrg_hull_part_component_place  (LrgHullPartComponent *self,
                                                          LrgEntity3D          *home,
                                                          gfloat               *out);
G_GNUC_INTERNAL gboolean _lrg_hull_entity_place          (LrgEntity3D          *entity,
                                                          LrgEntity3D          *home,
                                                          gfloat               *out);
/* It is (not) in a hull any more. */
G_GNUC_INTERNAL void     _lrg_hull_room_component_join   (LrgHullRoomComponent *self,
                                                          LrgHullComponent     *hull,
                                                          guint                 number);
G_GNUC_INTERNAL void     _lrg_hull_part_component_join   (LrgHullPartComponent *self,
                                                          LrgHullComponent     *hull,
                                                          guint                 number);
/* Shows what its wall has gone through. */
G_GNUC_INTERNAL void     _lrg_hull_part_component_show   (LrgHullPartComponent *self,
                                                          LrgHull              *hull,
                                                          gfloat                scale);
/* The controls of a room have changed. */
G_GNUC_INTERNAL void     _lrg_hull_component_steer_room  (LrgHullComponent     *self,
                                                          guint                 number,
                                                          const HullRoomPlan   *plan);

G_GNUC_INTERNAL gboolean _lrg_hull_component_get_room_kind (LrgHullComponent   *self,
                                                            guint               number,
                                                            LrgHullRoomKind    *out);

/* The frames of walls that have none of their own. */
G_GNUC_INTERNAL void     _lrg_hull_component_get_ribs    (LrgHullComponent     *self,
                                                          LrgHullWall          *wall);
/* m3/s all pumps of its tanks can move. */
G_GNUC_INTERNAL gdouble  _lrg_hull_component_get_pump_rate (LrgHullComponent   *self);

/* Water in rooms, jets and drops, in the space of the hull. */
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_make_water       (LrgHull              *self);
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_make_jets        (LrgHull              *self,
                                                          gdouble               time);

/* The wave of a hollow at @at (world) that folds up at @time meets hulls, bodies
 * and ears. */
G_GNUC_INTERNAL void     _lrg_hull_component_blow        (LrgHullComponent     *self,
                                                          const LrgHullEvent   *event);

G_END_DECLS
