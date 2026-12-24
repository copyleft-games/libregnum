/* lrg-air-gas-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirGas gives to LrgAirFlow: a picture of the rooms at one moment
 * that any thread can read.
 */

#pragma once

#include "lrg-air-gas.h"

G_BEGIN_DECLS

/* Air that goes through an opening one way. */
typedef struct
{
	guint  from;               /* rooms; 0: the outside */
	guint  to;
	gfloat center[3];
	gfloat normal[3];          /* from @from to @to */
	gfloat area;               /* m2, of its share of the opening */
	gfloat flow;               /* m3/s, of the air it comes from */
	gfloat speed;              /* m/s in the narrowest place */
} AirStream;

typedef struct
{
	LrgAirSnapshot *snap;
	LrgAirSample    outside;   /* at 0 m */
	gfloat          gravity;
	guint           n_rooms;   /* of the snapshot */
	LrgAirSample   *rooms;     /* one each, in the order of the snapshot */
	guint           n_index;
	guint          *index;     /* by the number of a room: its place in @rooms + 1, or 0 */
	gfloat         *height;    /* of the middle of each */
	guint          *first;     /* the first of its numbers in @by_room, n_rooms + 1 */
	guint          *by_room;   /* streams that touch it */
	guint           n_streams;
	AirStream      *streams;
} AirGasState;

G_GNUC_INTERNAL AirGasState * _lrg_air_gas_state_new    (LrgAirGas         *self);
G_GNUC_INTERNAL void          _lrg_air_gas_state_free   (AirGasState       *self);
/* The air at a point; its velocity is what streams do in
 * rooms, 0 outside.
 * FALSE in a wall. */
G_GNUC_INTERNAL gboolean      _lrg_air_gas_state_sample (const AirGasState *self,
                                                         const gfloat      *point,
                                                         LrgAirSample      *out);

/* Where the air of a fan is seen to come from or to go, instead of a grille with 5
 * m/s where it takes it: the middle, the way it blows, and m2. */
G_GNUC_INTERNAL void          _lrg_air_gas_set_grille   (LrgAirGas         *self,
                                                         guint              fan,
                                                         const gfloat      *middle,
                                                         const gfloat      *ahead,
                                                         gdouble            area);

/* cp - cv and cv (300 K) of what is in @content: J/(m3 K). */
G_GNUC_INTERNAL void          _lrg_air_heat_capacity    (const gfloat      *content,
                                                         gdouble            temperature,
                                                         gdouble           *out_r,
                                                         gdouble           *out_cv);

G_END_DECLS
