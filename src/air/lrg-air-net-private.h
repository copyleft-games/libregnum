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

G_END_DECLS
