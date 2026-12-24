/* lrg-air-flow-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How detailed flow gets into the state, and a query that leaves out what a
 * body does to the air itself.
 */

#pragma once

#include "lrg-air-flow.h"

G_BEGIN_DECLS

#define AIR_NO_MOVER G_MAXUINT

/* A box of cells in which the flow is known in detail.  Counted references
 * (g_atomic_rc_box), never changes. */
typedef struct
{
	gfloat  origin[3];
	gfloat  h;
	gint    n[3];
	gfloat *data;              /* 5 a cell: velocity, kelvin above the room, smoke kg/m3 */
} AirDetail;

G_GNUC_INTERNAL void     _lrg_air_detail_unref    (AirDetail    *self);

/* Takes the reference. */
G_GNUC_INTERNAL void     _lrg_air_flow_set_detail (LrgAirFlow   *self,
                                                   gconstpointer owner,
                                                   AirDetail    *detail);

/* As lrg_air_state_sample() without mover @skip; with @coarse without
 * details either, which is what surrounds them. */
G_GNUC_INTERNAL gboolean _lrg_air_state_sample    (LrgAirState  *self,
                                                   const gfloat *point,
                                                   guint         skip,
                                                   gboolean      coarse,
                                                   LrgAirSample *out);

/* What wind adds on a facade now, 0 in the calm. */
G_GNUC_INTERNAL gdouble  _lrg_air_flow_get_facade (LrgAirFlow   *self,
                                                   const gfloat *point,
                                                   const gfloat *normal);

G_END_DECLS
