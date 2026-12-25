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
	gboolean    made;            /* the material is what a level says it is made of */
	gdouble     made_thickness;  /* m of that, 0 when it is not said */
	gboolean    half;
	gdouble     holds;
	gdouble     open;
	gboolean    broken;
	const gchar *from;
	const gchar *to;
} HullPartPlan;

/* How a wall is bent, in its own space. */
typedef struct
{
	LrgHullWall wall;
	gboolean    half;
	gfloat      bays;
	gboolean    framed;
	gfloat      in;                    /* m, elastic, in the middle of a bay */
	gfloat      ring;                  /* at the frames */
	gfloat      shorter;
	gfloat      dent;
	gfloat      oval;
	gfloat      fold;                  /* 0 to 1 */
	guint       lobes;
	gfloat      turned;
	gfloat      shift[3];
	gboolean    torn;
} HullBend;

/* @scale: how much more of what is elastic. */
G_GNUC_INTERNAL void          _lrg_hull_bend_init        (HullBend       *self,
                                                          const HullPart *part,
                                                          gfloat          scale,
                                                          gboolean        half);
G_GNUC_INTERNAL gfloat        _lrg_hull_bend_measure     (const HullBend *self);
G_GNUC_INTERNAL void          _lrg_hull_bend_at          (const HullBend *self,
                                                          gfloat          u,
                                                          gfloat          v,
                                                          gfloat         *out);
/* @axis: which axes of the entity are those of the wall; @scale: of the entity,
 * turned round; @down: in the hull. */
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_bend_make_mesh   (const HullBend *self,
                                                          const HullPart *part,
                                                          const guint    *axis,
                                                          const gfloat   *scale,
                                                          gfloat          thick,
                                                          const gfloat   *down);
/* Normals for a mesh whose smooth parts share their corners. */
G_GNUC_INTERNAL void          _lrg_hull_smooth           (LrgMeshData    *mesh);
G_GNUC_INTERNAL gfloat        _lrg_hull_find_on          (const HullPart *part,
                                                          const gfloat   *at,
                                                          gfloat         *out_u,
                                                          gfloat         *out_v);
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_make_cracks_mesh (LrgHull        *self,
                                                          gfloat          scale);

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
G_GNUC_INTERNAL gboolean _lrg_hull_part_component_show   (LrgHullPartComponent *self,
                                                          LrgHull              *hull,
                                                          gfloat                scale,
                                                          gboolean              may);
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

/* Jets, drops, mist, bubbles and pieces. */
typedef struct _HullSpray HullSpray;

G_GNUC_INTERNAL HullSpray *   _lrg_hull_spray_new          (void);
G_GNUC_INTERNAL void          _lrg_hull_spray_free         (HullSpray      *self);
G_GNUC_INTERNAL void          _lrg_hull_spray_step         (HullSpray      *self,
                                                            LrgHull        *hull,
                                                            gfloat          dt,
                                                            gboolean        jets);
G_GNUC_INTERNAL void          _lrg_hull_spray_implode      (HullSpray      *self,
                                                            LrgHull        *hull,
                                                            const HullPart *part);
G_GNUC_INTERNAL void          _lrg_hull_spray_collect      (HullSpray      *self,
                                                            LrgComponent   *owner,
                                                            LrgHull        *hull,
                                                            LrgRenderList  *list);
G_GNUC_INTERNAL guint         _lrg_hull_spray_get_n_pieces (HullSpray      *self);
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_spray_make_pieces  (HullSpray      *self,
                                                            LrgHull        *hull);
/* W of the jets into a room, and where the strongest hits, in the hull. */
G_GNUC_INTERNAL gfloat        _lrg_hull_spray_get_beat     (HullSpray      *self,
                                                            guint           room,
                                                            gfloat         *out_at);

/* Water in rooms and on walls, in the space of the hull. */
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_make_water       (LrgHull              *self,
                                                          HullSpray            *spray,
                                                          gdouble               time);
G_GNUC_INTERNAL LrgMeshData * _lrg_hull_make_runs        (LrgHull              *self,
                                                          gdouble               time);

/* The wave of a hollow at @at (world) that folds up at @time meets hulls, bodies
 * and ears. */
G_GNUC_INTERNAL void     _lrg_hull_component_blow        (LrgHullComponent     *self,
                                                          const LrgHullEvent   *event);

G_END_DECLS
