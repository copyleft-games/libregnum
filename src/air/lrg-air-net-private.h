/* lrg-air-net-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What guns, charges and panes ask the LrgAirNet of their level.  Without one
 * every machine decides for itself, as in a game for one.
 */

#pragma once

#include "../depth/lrg-hull.h"
#include "../ecs/lrg-component.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-air-net.h"

G_BEGIN_DECLS

typedef struct
{
	gdouble time;
	guint   number;
	guint   rounds;              /* that are left after it */
	guint   first;
	guint64 luck;                /* before it */
	gfloat  at[3];
	gfloat  ahead[3];
	gfloat  up[3];
} AirNetShot;

typedef struct
{
	gdouble  time;
	gdouble  pressure;
	guint64  luck;
	gboolean pushed;
	gfloat   velocity[3];
} AirNetPane;

/* Whether somebody else decides what happens in @world. */
G_GNUC_INTERNAL gboolean _lrg_air_net_is_guest  (LrgWorld3D       *world);

/* On the host: something happened. */
G_GNUC_INTERNAL void     _lrg_air_net_tell_shot (LrgWorld3D       *world,
                                                 LrgEntity3D      *gun,
                                                 const AirNetShot *shot);
G_GNUC_INTERNAL void     _lrg_air_net_tell_blast (LrgWorld3D      *world,
                                                  LrgEntity3D     *charge,
                                                  gdouble          time);
G_GNUC_INTERNAL void     _lrg_air_net_tell_pane (LrgWorld3D       *world,
                                                 LrgEntity3D      *pane,
                                                 const AirNetPane *how);

/* A hull as it is after something was decided about it. */
G_GNUC_INTERNAL void     _lrg_air_net_tell_hull (LrgWorld3D         *world,
                                                 LrgEntity3D        *hull,
                                                 gdouble             time,
                                                 GBytes             *state,
                                                 const LrgHullEvent *event);

/* On a guest: what the host said of @entity for the time before @until, first
 * things first, in the time of this world.  FALSE for nothing (more). */
G_GNUC_INTERNAL gboolean _lrg_air_net_next_shot (LrgWorld3D       *world,
                                                 LrgEntity3D      *gun,
                                                 gdouble           until,
                                                 AirNetShot       *out);
G_GNUC_INTERNAL gboolean _lrg_air_net_next_blast (LrgWorld3D      *world,
                                                  LrgEntity3D     *charge,
                                                  gdouble          until,
                                                  gdouble         *out_time);
G_GNUC_INTERNAL gboolean _lrg_air_net_next_pane (LrgWorld3D       *world,
                                                 LrgEntity3D      *pane,
                                                 gdouble           until,
                                                 AirNetPane       *out);
G_GNUC_INTERNAL gboolean _lrg_air_net_next_hull (LrgWorld3D       *world,
                                                 LrgEntity3D      *hull,
                                                 gdouble           until,
                                                 GBytes          **out_state,
                                                 LrgHullEvent     *out);

/* ==========================================================================
 * Things: feet, guns, fires and smoke (lrg-air-net-things.c)
 * ========================================================================== */

typedef struct _AirNetThings AirNetThings;

typedef enum
{
	AIR_NET_THING_IS,            /* how it is since that time */
	AIR_NET_THING_DOES,          /* how it was just before something came of it: a shot, a step */
	AIR_NET_THING_MARKS          /* what a walker3d has left on floors */
} AirNetHow;

/* What the host said of a component. */
typedef struct
{
	AirNetHow  how;
	gdouble    time;                 /* when, in the time of this world */
	gdouble    host_time;
	GBytes    *state;
	AirNetShot shot;                 /* where the muzzle was, of a firearm3d that DOES */
} AirNetTold;

/* Whether the host decides about @component, and says so: it waits for its word then. */
G_GNUC_INTERNAL gboolean _lrg_air_net_is_told    (LrgComponent     *component);
/* Whether this is a host that tells of such things. */
G_GNUC_INTERNAL gboolean _lrg_air_net_tells      (LrgWorld3D       *world);
/* On the host: something is about to come of the state that @component has now.  @shot is where a
 * muzzle is, else NULL. */
G_GNUC_INTERNAL void     _lrg_air_net_tell_thing (LrgComponent     *component,
                                                  gdouble           time,
                                                  const AirNetShot *shot);
/* On a guest: the next that was said for the time before the end of this step.  Free it with
 * _lrg_air_net_told_clear(). */
G_GNUC_INTERNAL gboolean _lrg_air_net_next_thing (LrgComponent     *component,
                                                  gfloat            step,
                                                  AirNetTold       *out);
G_GNUC_INTERNAL void     _lrg_air_net_told_clear (AirNetTold       *told);
/* All of @state, or nothing. */
G_GNUC_INTERNAL gboolean _lrg_air_net_load       (gpointer          stateful,
                                                  GBytes           *state);

/* Between lrg-air-net.c and lrg-air-net-things.c */
G_GNUC_INTERNAL AirNetThings * _lrg_air_net_things_new  (LrgAirNet    *net);
G_GNUC_INTERNAL void           _lrg_air_net_things_free (AirNetThings *self);
G_GNUC_INTERNAL AirNetThings * _lrg_air_net_get_things  (LrgWorld3D   *world);
G_GNUC_INTERNAL gdouble        _lrg_air_net_time_here   (LrgAirNet    *net,
                                                         gdouble       host_time);
/* How much older than @host_time it is here now. */
G_GNUC_INTERNAL gdouble        _lrg_air_net_time_apart  (LrgAirNet    *net,
                                                         gdouble       host_time);
/* What has happened, or with @states how things are; each message begins with @head. */
G_GNUC_INTERNAL GPtrArray *    _lrg_air_net_things_pack (AirNetThings *self,
                                                         LrgWorld3D   *world,
                                                         GBytes       *head,
                                                         gboolean      states,
                                                         gboolean      all,
                                                         guint         most);
/* @data: what follows the head.  FALSE, and nothing has changed, for what is damaged */
G_GNUC_INTERNAL gboolean       _lrg_air_net_things_take (AirNetThings *self,
                                                         LrgWorld3D   *world,
                                                         const guint8 *data,
                                                         gsize         size,
                                                         gdouble       time);
G_GNUC_INTERNAL gboolean       _lrg_air_net_things_need (AirNetThings *self);

G_END_DECLS
